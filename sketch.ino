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
