/*
  Trabalho C2 - Microprocessadores e Microcontroladores
  Controlador de luminosidade - ATmega328P / Arduino Uno / Wokwi

  A0 (PC0/ADC0): potenciometro
  D2 (PD2/INT0): botao com pull-up interno
  D3 (PD3/OC2B): LED principal - PWM Timer2
  D8 (PB0): LED indicador (aceso no modo PISCA)
  D1 (PD1/TXD): USART0 - monitor serial do Wokwi

  Sem pinMode, digitalRead, digitalWrite, analogRead, analogWrite,
  attachInterrupt ou delay. USART diretamente por registradores.
*/

#include <Arduino.h>
#include <avr/io.h>
#include <avr/interrupt.h>
#include <util/atomic.h>
#include <stdio.h>
#include <stdint.h>

// Apenas a ISR do Timer1 modifica este contador de 32 bits.
volatile uint32_t tempoMs = 0;

// A ISR da INT0 sinaliza um pressionamento e mascara novas interrupcoes.
volatile uint8_t eventoINT0 = 0;

const uint16_t DEBOUNCE_MS = 30;
const uint16_t SEMIPERIODO_PISCA_MS = 250;
const uint16_t PERIODO_ADC_MS = 10;
const uint16_t PERIODO_SERIAL_MS = 1000;

enum Modo : uint8_t { MANUAL = 0, PISCA = 1 };
enum EstadoBotao : uint8_t {
  BOTAO_ARMADO,
  CONFIRMAR_PRESSAO,
  AGUARDAR_LIBERACAO,
  CONFIRMAR_LIBERACAO
};

Modo modoAtual = MANUAL;
EstadoBotao estadoBotao = BOTAO_ARMADO;
uint32_t instanteDebounce = 0;
uint32_t instantePisca = 0;
uint32_t instanteADC = 0;
uint32_t instanteSerial = 0;

bool ledPiscaLigado = false;
bool adcEmConversao = false;
uint16_t leituraADC = 0;
uint8_t ultimoPWM = 254; // Valor inicial artificial: obriga a primeira atualizacao.

// Apenas a execucao principal acessa estas variaveis: nao precisam volatile.
char linhaSerial[48];
uint8_t tamanhoSerial = 0;
uint8_t posicaoSerial = 0;

ISR(TIMER1_COMPA_vect) {
  ++tempoMs;  // Um tick a cada 1 ms (Timer1 CTC).
}

ISR(INT0_vect) {
  // Elimina novas interrupcoes durante o debounce. A ISR permanece curta.
  EIMSK &= (uint8_t)~_BV(INT0);
  eventoINT0 = 1;
}

uint32_t lerTempoMs() {
  uint32_t copia;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    copia = tempoMs;
  }
  return copia;
}

void configurarGPIO() {
  // LED de modo: D8 = PB0, saida inicialmente em nivel baixo.
  PORTB &= (uint8_t)~_BV(PORTB0);
  DDRB |= _BV(DDB0);

  // Potenciometro: A0 = PC0, entrada sem pull-up.
  DDRC &= (uint8_t)~_BV(DDC0);
  PORTC &= (uint8_t)~_BV(PORTC0);

  // Botao: D2 = PD2, entrada com pull-up interno.
  DDRD &= (uint8_t)~_BV(DDD2);
  PORTD |= _BV(PORTD2);

  // LED principal: D3 = PD3, saida inicialmente desligada.
  PORTD &= (uint8_t)~_BV(PORTD3);
  DDRD |= _BV(DDD3);
}

void configurarTimer1() {
  TCCR1A = 0;
  TCCR1B = 0;              // Para o contador antes da configuracao.
  TCNT1 = 0;
  OCR1A = 249;             // 16 MHz / (64 * (249 + 1)) = 1000 Hz.
  TIFR1 = _BV(OCF1A);     // Limpa flag de comparacao pendente, se houver.
  TIMSK1 = _BV(OCIE1A);   // Interrupcao de comparacao A.
  TCCR1B = _BV(WGM12) | _BV(CS11) | _BV(CS10); // CTC; prescaler 64.
}

void configurarINT0() {
  EIMSK &= (uint8_t)~_BV(INT0);
  EICRA = (EICRA & (uint8_t)~(_BV(ISC01) | _BV(ISC00))) | _BV(ISC01);
  EIFR = _BV(INTF0);      // Escrita de 1 limpa a flag.
  eventoINT0 = 0;
  EIMSK |= _BV(INT0);     // Habilita INT0 em borda de descida.
}

void configurarADC() {
  // AVcc como referencia, resultado ajustado a direita, canal ADC0.
  ADMUX = _BV(REFS0);
  ADCSRB = 0;
  DIDR0 |= _BV(ADC0D); // Desabilita buffer digital na entrada analogica.
  // ADEN=1 e prescaler=128; clock ADC: 16 MHz / 128 = 125 kHz.
  ADCSRA = _BV(ADEN) | _BV(ADPS2) | _BV(ADPS1) | _BV(ADPS0);
}

void configurarTimer2PWM() {
  TCCR2A = _BV(WGM20); // Phase Correct PWM 8 bits; OC2B desligado inicialmente.
  TCCR2B = _BV(CS22);  // Prescaler 64; WGM22=0.
  TCNT2 = 0;
  OCR2B = 0;
}

void configurarUSART0() {
  // Assincrono, 9600 baud, 8 bits, sem paridade, 1 stop (8N1).
  // UBRR = 16 MHz / (16 * 9600) - 1 ~= 103 (erro nominal ~0,16%).
  UCSR0B = 0; // Desabilita UART enquanto configura.
  UCSR0A = 0; // U2X0 = 0, modo normal.
  UBRR0H = 0;
  UBRR0L = 103;
  UCSR0C = _BV(UCSZ01) | _BV(UCSZ00); // 8 bits, 1 stop, sem paridade.
  UCSR0B = _BV(TXEN0); // Transmissor habilitado; sem interrupcoes UART.
}

bool botaoEstaPressionado() {
  return (PIND & _BV(PIND2)) == 0; // Nivel baixo: botao pressionado.
}

void trocarModo(uint32_t agora) {
  if (modoAtual == MANUAL) {
    modoAtual = PISCA;
    instantePisca = agora;
    ledPiscaLigado = true; // Primeiro semiperiodo inicia aceso.
    PORTB |= _BV(PORTB0); // LED de modo ligado.
  } else {
    modoAtual = MANUAL;
    ledPiscaLigado = false;
    PORTB &= (uint8_t)~_BV(PORTB0); // LED de modo desligado.
  }
}

void atualizarBotao(uint32_t agora) {
  switch (estadoBotao) {
    case BOTAO_ARMADO:
      if (eventoINT0 != 0) {
        eventoINT0 = 0;
        instanteDebounce = agora;
        estadoBotao = CONFIRMAR_PRESSAO;
      }
      break;

    case CONFIRMAR_PRESSAO:
      if ((uint32_t)(agora - instanteDebounce) >= DEBOUNCE_MS) {
        if (botaoEstaPressionado()) {
          trocarModo(agora); // Uma unica alternancia por pressao confirmada.
          estadoBotao = AGUARDAR_LIBERACAO;
        } else {
          // Pulso invalido: exigir liberacao estavel antes de rearmar.
          instanteDebounce = agora;
          estadoBotao = CONFIRMAR_LIBERACAO;
        }
      }
      break;

    case AGUARDAR_LIBERACAO:
      if (!botaoEstaPressionado()) {
        instanteDebounce = agora;
        estadoBotao = CONFIRMAR_LIBERACAO;
      }
      break;

    case CONFIRMAR_LIBERACAO:
      if (botaoEstaPressionado()) {
        estadoBotao = AGUARDAR_LIBERACAO;
      } else if ((uint32_t)(agora - instanteDebounce) >= DEBOUNCE_MS) {
        EIFR = _BV(INTF0); // Descarta eventual borda pendente do repique.
        EIMSK |= _BV(INT0); // Rearma para o proximo pressionamento.
        estadoBotao = BOTAO_ARMADO;
      }
      break;
  }
}

void atualizarADC(uint32_t agora) {
  if (adcEmConversao && (ADCSRA & _BV(ADSC)) == 0) {
    leituraADC = ADC; // Acesso de 16 bits: le ADCL antes de ADCH.
    adcEmConversao = false;
  }

  if (!adcEmConversao && (uint32_t)(agora - instanteADC) >= PERIODO_ADC_MS) {
    instanteADC = agora;
    ADCSRA |= _BV(ADSC); // Inicia conversao; nao fica esperando terminar.
    adcEmConversao = true;
  }
}

void atualizarPisca(uint32_t agora) {
  if (modoAtual == PISCA &&
      (uint32_t)(agora - instantePisca) >= SEMIPERIODO_PISCA_MS) {
    // Mantem a fase do Timer1 mesmo se uma iteracao atrasar alguns ticks.
    uint32_t semiperiodos = (uint32_t)(agora - instantePisca) / SEMIPERIODO_PISCA_MS;
    instantePisca += semiperiodos * SEMIPERIODO_PISCA_MS;
    if ((semiperiodos & 1U) != 0) {
      ledPiscaLigado = !ledPiscaLigado;
    }
  }
}

void aplicarPWM(uint8_t duty) {
  if (duty == ultimoPWM) return;
  ultimoPWM = duty;

  if (duty == 0) {
    // Forca 0% sem os pulsos residuais possiveis nos extremos do PWM.
    TCCR2A &= (uint8_t)~(_BV(COM2B1) | _BV(COM2B0));
    PORTD &= (uint8_t)~_BV(PORTD3);
  } else if (duty == 255) {
    // Forca 100% e garante LED totalmente ligado no modo PISCA.
    TCCR2A &= (uint8_t)~(_BV(COM2B1) | _BV(COM2B0));
    PORTD |= _BV(PORTD3);
  } else {
    OCR2B = duty;
    // PWM nao invertido (COM2B1=1, COM2B0=0) em OC2B/D3.
    TCCR2A = (TCCR2A & (uint8_t)~_BV(COM2B0)) | _BV(COM2B1);
  }
}

void atualizarSaidaLED() {
  uint8_t duty;
  if (modoAtual == MANUAL) {
    duty = (uint8_t)(leituraADC >> 2); // 10 bits -> 8 bits.
  } else {
    duty = ledPiscaLigado ? 255 : 0; // Nao depende do potenciometro.
  }
  aplicarPWM(duty);
}

void prepararLinhaSerial(uint32_t agora) {
  if ((uint32_t)(agora - instanteSerial) < PERIODO_SERIAL_MS) return;
  // A proxima transmissao so comeca apos liberar o buffer anterior.
  if (posicaoSerial < tamanhoSerial) return;

  instanteSerial += PERIODO_SERIAL_MS;
  // Escala nominal do ADC em centivolts: 0..500, arredondamento inteiro.
  uint16_t centivolts = (uint16_t)(((uint32_t)leituraADC * 500UL + 511UL) / 1023UL);
  uint16_t parteInteira = centivolts / 100;
  uint16_t parteDecimal = centivolts % 100;
  const char *nomeModo = (modoAtual == MANUAL) ? "MANUAL" : "PISCA";

  int n = snprintf(linhaSerial, sizeof(linhaSerial),
                   "modo=%-6s adc=%u v=%u.%02u\n",
                   nomeModo, (unsigned)leituraADC,
                   (unsigned)parteInteira, (unsigned)parteDecimal);
  if (n > 0 && n < (int)sizeof(linhaSerial)) {
    posicaoSerial = 0;
    tamanhoSerial = (uint8_t)n;
  }
}

void transmitirUSARTNaoBloqueante() {
  if (posicaoSerial < tamanhoSerial && (UCSR0A & _BV(UDRE0))) {
    // Envia no maximo um byte por iteracao; nunca espera pela UART.
    UDR0 = (uint8_t)linhaSerial[posicaoSerial++];
  }
}

void setup() {
  cli();
  configurarGPIO();
  configurarADC();
  configurarTimer2PWM();
  configurarUSART0();
  configurarTimer1();
  configurarINT0();
  sei();
  aplicarPWM(0); // Inicialmente apagado ate a primeira leitura do ADC.
}

void loop() {
  const uint32_t agora = lerTempoMs();
  atualizarADC(agora);
  atualizarBotao(agora);
  atualizarPisca(agora);
  atualizarSaidaLED();
  prepararLinhaSerial(agora);
  transmitirUSARTNaoBloqueante();
}
