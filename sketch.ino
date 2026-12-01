#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// C3 - controle automatico de iluminacao (Arduino Uno R3).
const uint8_t PIN_LDR = A0;
const uint8_t PIN_EMERGENCIA = 2; // INT0, borda de descida
const uint8_t PIN_RESET = 3;
const uint8_t PIN_AUTO = 4;
const uint8_t PIN_ALERTA = 8;
const uint8_t PIN_LUZ = 9; // PWM
const uint32_t TEMPO_DEBOUNCE = 30;
const uint32_t PERIODO_ADC = 50;
const uint32_t PERIODO_LCD = 200;
const int HISTERESE = 30;
const int LIMIAR_MIN = 100, LIMIAR_MAX = 900;

LiquidCrystal_I2C lcd(0x27, 16, 2);
enum Estado { DESLIGADO, MONITORANDO, ILUMINANDO, BLOQUEADO };
Estado estado = DESLIGADO;
int adc = 0, limiar = 500;
uint8_t pwm = 0;
volatile bool eventoEmergencia = false;
uint32_t ultimoADC = 0, ultimoLCD = 0;

// Debounce por tempo: retorna true somente na transicao estavel para LOW.
struct Entrada {
  uint8_t pino;
  bool bruto, estavel;
  uint32_t mudou;
  explicit Entrada(uint8_t p) : pino(p), bruto(false), estavel(false), mudou(0) {}
  void iniciar(uint32_t agora) {
    pinMode(pino, INPUT_PULLUP);
    bruto = estavel = (digitalRead(pino) == LOW);
    mudou = agora;
  }
  bool atualizar(uint32_t agora) {
    bool leitura = (digitalRead(pino) == LOW);
    if (leitura != bruto) { bruto = leitura; mudou = agora; }
    if (bruto != estavel && uint32_t(agora - mudou) >= TEMPO_DEBOUNCE) {
      estavel = bruto;
      return estavel;
    }
    return false;
  }
};
Entrada chaveAuto(PIN_AUTO), botaoReset(PIN_RESET), botaoEmergencia(PIN_EMERGENCIA);

// Buffers fixos: sem String dinamica, espera de linha ou timeout bloqueante.
char rx[32], tx[96];
uint8_t rxLen = 0, txPos = 0;
bool rxExcedido = false;
char anterior0[17] = "", anterior1[17] = "";

void isrEmergencia() { eventoEmergencia = true; }

bool consumirEmergencia() {
  // Secao critica curta: leitura + limpeza do flag sem perder evento entre elas.
  noInterrupts();
  bool ocorreu = eventoEmergencia;
  eventoEmergencia = false;
  interrupts();
  return ocorreu;
}

const char* nomeEstado() {
  switch (estado) {
    case DESLIGADO: return "DESLIGADO";
    case MONITORANDO: return "MONITORANDO";
    case ILUMINANDO: return "ILUMINANDO";
    case BLOQUEADO: return "BLOQUEADO";
  }
  return "INVALIDO";
}

void lerADC(uint32_t agora) {
  if (uint32_t(agora - ultimoADC) >= PERIODO_ADC) {
    ultimoADC = agora;
    adc = analogRead(PIN_LDR); // 0..1023; valor maior indica menos luz
  }
}

void atualizarEstado(bool emergencia, bool resetPressionado) {
  // Emergencia tem prioridade inclusive sobre o reset.
  if (emergencia) { estado = BLOQUEADO; return; }
  switch (estado) {
    case BLOQUEADO:
      // Rearme exige chave OFF, botao de emergencia solto e novo toque no reset.
      if (resetPressionado && !chaveAuto.estavel && !chaveAuto.bruto &&
          !botaoEmergencia.estavel && !botaoEmergencia.bruto) estado = DESLIGADO;
      break;
    case DESLIGADO:
      if (chaveAuto.estavel) estado = adc >= limiar ? ILUMINANDO : MONITORANDO;
      break;
    case MONITORANDO:
      if (!chaveAuto.estavel) estado = DESLIGADO;
      else if (adc >= limiar) estado = ILUMINANDO;
      break;
    case ILUMINANDO:
      if (!chaveAuto.estavel) estado = DESLIGADO;
      else if (adc <= limiar - HISTERESE) estado = MONITORANDO;
      break;
  }
}

void atualizarSaidas() {
  pwm = 0;
  if (estado == ILUMINANDO) {
    int excesso = adc - limiar;
    if (excesso < 0) excesso = 0;
    // 80 no limiar, 255 na escuridao maxima; long evita overflow no AVR.
    pwm = uint8_t(80L + 175L * excesso / (1023 - limiar));
  }
  analogWrite(PIN_LUZ, pwm);
  digitalWrite(PIN_ALERTA, estado == BLOQUEADO ? HIGH : LOW);
}

void escreverLinha(uint8_t linha, const char* texto, char* anterior) {
  char preenchida[17];
  snprintf(preenchida, sizeof(preenchida), "%-16.16s", texto);
  if (strcmp(preenchida, anterior) != 0) {
    lcd.setCursor(0, linha);
    lcd.print(preenchida);
    strcpy(anterior, preenchida);
  }
}

void atualizarLCD(uint32_t agora) {
  if (uint32_t(agora - ultimoLCD) < PERIODO_LCD) return;
  ultimoLCD = agora;
  char linha[17];
  snprintf(linha, sizeof(linha), "A:%04u L:%04u", unsigned(adc), unsigned(limiar));
  escreverLinha(0, nomeEstado(), anterior0);
  escreverLinha(1, linha, anterior1);
}

void responder(const char* mensagem) {
  snprintf(tx, sizeof(tx), "%s\n", mensagem);
  txPos = 0;
}

void interpretarComando() {
  if (rxExcedido) { responder("ERRO: linha longa"); return; }
  if (strcmp(rx, "HELP") == 0) {
    responder("HELP | STATUS | SET LIMIAR 100..900");
  } else if (strcmp(rx, "STATUS") == 0) {
    snprintf(tx, sizeof(tx), "ESTADO=%s ADC=%d LIMIAR=%d PWM=%u AUTO=%u\n",
             nomeEstado(), adc, limiar, unsigned(pwm), unsigned(chaveAuto.estavel));
    txPos = 0;
  } else if (strncmp(rx, "SET LIMIAR ", 11) == 0) {
    const char* p = rx + 11;
    int valor = 0;
    bool valido = (*p != '\0');
    // No maximo tres digitos; evita overflow e aceita apenas inteiros decimais.
    for (uint8_t i = 0; *p; ++p, ++i) {
      if (i >= 3 || *p < '0' || *p > '9') { valido = false; break; }
      valor = valor * 10 + (*p - '0');
    }
    if (!valido || valor < LIMIAR_MIN || valor > LIMIAR_MAX) {
      responder("ERRO: limiar deve estar entre 100 e 900");
    } else {
      limiar = valor;
      snprintf(tx, sizeof(tx), "OK LIMIAR=%d\n", limiar);
      txPos = 0;
    }
  } else if (rxLen != 0) {
    responder("ERRO: comando invalido; use HELP");
  }
}

void atenderSerial() {
  // Envia ate 16 bytes por passagem, somente se houver espaco no buffer UART.
  for (uint8_t i = 0; i < 16 && tx[txPos] && Serial.availableForWrite() > 0; ++i)
    Serial.write(uint8_t(tx[txPos++]));
  if (tx[txPos]) return; // resposta pendente: nao sobrescrever
  tx[0] = '\0'; txPos = 0;
  // Consome ate 16 bytes disponiveis; nunca espera uma linha completa.
  for (uint8_t i = 0; i < 16 && Serial.available() > 0; ++i) {
    char c = char(Serial.read());
    if (c == '\r' || c == '\n') {
      rx[rxLen] = '\0';
      interpretarComando();
      rxLen = 0; rxExcedido = false;
      if (tx[0]) break;
    } else if (rxLen < sizeof(rx) - 1) {
      rx[rxLen++] = c;
    } else {
      rxExcedido = true; // descarta ate o terminador, sem executar prefixo
    }
  }
}

void setup() {
  pinMode(PIN_LUZ, OUTPUT); pinMode(PIN_ALERTA, OUTPUT);
  analogWrite(PIN_LUZ, 0); digitalWrite(PIN_ALERTA, LOW);
  uint32_t agora = millis();
  chaveAuto.iniciar(agora); botaoReset.iniciar(agora); botaoEmergencia.iniciar(agora);
  attachInterrupt(digitalPinToInterrupt(PIN_EMERGENCIA), isrEmergencia, FALLING);
  if (digitalRead(PIN_EMERGENCIA) == LOW) eventoEmergencia = true;
  Serial.begin(115200);
  lcd.init(); lcd.backlight();
  adc = analogRead(PIN_LDR);
  ultimoADC = millis(); ultimoLCD = ultimoADC - PERIODO_LCD;
  responder("C3 ILUMINACAO - digite HELP");
}

void loop() {
  uint32_t agora = millis();
  chaveAuto.atualizar(agora);
  bool resetPressionado = botaoReset.atualizar(agora);
  botaoEmergencia.atualizar(agora); // estabilidade na liberacao, nao substitui ISR
  lerADC(agora);
  atualizarEstado(consumirEmergencia(), resetPressionado);
  atualizarSaidas();
  atenderSerial(); // novo limiar entra em vigor na proxima passagem
  atualizarLCD(agora);
}
