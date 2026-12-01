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
