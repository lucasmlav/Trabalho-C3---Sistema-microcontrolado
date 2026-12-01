# Controle automático de iluminação com bloqueio de emergência

**Trabalho C3 — Microprocessadores e Microcontroladores — 2026/2**  
**Professor:** Prof. D.Sc. Eng. Otávio Lube dos Santos  
**Autor:** [preencher com o nome do estudante]  
**Prazo:** 07/12/2026, às 23h59.

> Tema proposto para comunicação ao professor antes de iniciar o desenvolvimento acadêmico. O firmware e o circuito foram preparados; as verificações locais com periféricos simulados por software foram aprovadas. A compilação para AVR e a execução no Wokwi ainda precisam ser realizadas. 

## 1. Problema e objetivo

Em ambientes de circulação e trabalho, a iluminação pode permanecer ligada mesmo quando há luz natural suficiente. Este protótipo controla uma fonte luminosa de baixa potência a partir de um sensor de luminosidade, com habilitação manual, ajuste de limiar e bloqueio de emergência. O objetivo é demonstrar integração de periféricos de um microcontrolador, e não medir economia de energia ou garantir segurança de instalações reais.

O Arduino Uno lê a saída analógica do LDR, decide se é necessário iluminar e ajusta a intensidade de um LED branco por PWM. Um LED vermelho sinaliza bloqueio. O LCD informa o estado, a leitura do ADC e o limiar. Uma chave habilita o modo automático; um botão de emergência provoca o bloqueio por interrupção e um segundo botão rearma o sistema em condições específicas.

## 2. Requisitos

| ID | Requisito funcional |
|---|---|
| RF01 | Ler o sensor LDR via ADC, de 0 a 1023. |
| RF02 | Ler a chave de habilitação e os botões de emergência e rearme. |
| RF03 | Acionar o LED branco por PWM e o LED vermelho por saída digital. |
| RF04 | Exibir estado, ADC e limiar no LCD I2C. |
| RF05 | Controlar a operação por uma FSM de quatro estados. |
| RF06 | Bloquear a iluminação por interrupção externa, até rearme autorizado. |
| RF07 | Consultar estado e ajustar limiar pela serial, validando entradas. |
| RF08 | Evitar alternância excessiva próximo ao limiar por histerese. |

| ID | Requisito não funcional |
|---|---|
| RNF01 | Firmware modular, sem `delay()` ou espera indefinida nas tarefas da aplicação. |
| RNF02 | Agendamento cooperativo: ADC a cada 50 ms e LCD a cada 200 ms (intervalos mínimos nominais; não são garantias de tempo real). |
| RNF03 | Debounce de 30 ms para chave e rearme; liberação de emergência também estabilizada. |
| RNF04 | Circuito compatível com componentes documentados no Wokwi; confirmação experimental pendente. |
| RNF05 | Buffers seriais fixos, comandos validados e processamento limitado por passagem. |

## 3. Componentes

| Qtde. | Componente | Função |
|---:|---|---|
| 1 | Arduino Uno R3 (ATmega328P) | Processamento, ADC, PWM, USART, INT0, I2C |
| 1 | Módulo fotoresistor LDR | Entrada analógica de luminosidade |
| 1 | Chave deslizante SPDT | Habilitação do modo automático |
| 1 | Botão vermelho | Emergência por interrupção |
| 1 | Botão verde | Rearme lógico |
| 1 | LED branco | Representação da luminária, PWM |
| 1 | LED vermelho | Indicação de bloqueio |
| 2 | Resistores de 220 Ω | Limitação de corrente dos LEDs |
| 1 | LCD1602 I2C | Interface de acompanhamento |

São quatro entradas físicas, incluindo o LDR, e duas saídas físicas independentes do LCD.

## 4. Diagrama de blocos

```mermaid
flowchart LR
    L[Sensor LDR] --> A[ADC A0]
    C[Chave AUTO] --> G[GPIO D4]
    R[Botao RESET] --> H[GPIO D3]
    E[Botao EMERG] --> I[INT0 D2]
    A --> F[Firmware / FSM]
    G --> F
    H --> F
    I --> F
    S[Monitor serial] <-->|USART| F
    F --> P[PWM D9]
    P --> W[LED branco]
    F --> D[GPIO D8]
    D --> V[LED vermelho]
    F -->|I2C A4/A5| LCD[LCD 1602 - 0x27]
    T[millis / Timer0] --> F
```

## 5. Mapa de pinos e endereços

| Componente / terminal | Conexão | Tipo e função |
|---|---|---|
| LDR AO | A0 | ADC de 10 bits |
| LDR VCC / GND | 5V / GND.2 | Alimentação |
| LDR DO | Sem conexão | Saída digital não usada |
| Chave AUTO terminal 2 | D4 | Entrada `INPUT_PULLUP` |
| Chave AUTO terminal 3 | GND.3 | Direita = ON, LOW |
| Chave AUTO terminal 1 | Sem conexão | Esquerda = OFF, HIGH |
| EMERG 1.l / 2.l | D2 / GND.3 | INT0, `FALLING`, ativo em LOW |
| RESET 1.l / 2.l | D3 / GND.3 | GPIO, ativo em LOW |
| LED branco anodo A | D9 via R1 (220 Ω) | PWM, Timer1 no Uno |
| LED branco catodo C | GND.1 | Retorno |
| LED vermelho anodo A | D8 via R2 (220 Ω) | Saída digital |
| LED vermelho catodo C | GND.1 | Retorno |
| LCD SDA / SCL | A4 / A5 | I2C, endereço 0x27 |
| LCD VCC / GND | 5V / GND.2 | Alimentação |
| Monitor serial | USART D0 RX / D1 TX | Associação automática no Wokwi; 115200 baud |

Os três GND são comuns na placa. Os terminais laterais equivalentes dos botões não precisam de ligações adicionais. D3 é usado como GPIO, não como segunda interrupção. Não há reconfiguração do Timer0 nem do Timer1.

## 6. Máquina de estados

```mermaid
stateDiagram-v2
    [*] --> DESLIGADO
    DESLIGADO --> MONITORANDO: AUTO ON e ADC menor que L
    DESLIGADO --> ILUMINANDO: AUTO ON e ADC maior ou igual a L
    MONITORANDO --> ILUMINANDO: ADC maior ou igual a L
    ILUMINANDO --> MONITORANDO: ADC menor ou igual a L - 30
    MONITORANDO --> DESLIGADO: AUTO OFF
    ILUMINANDO --> DESLIGADO: AUTO OFF
    DESLIGADO --> BLOQUEADO: EMERG
    MONITORANDO --> BLOQUEADO: EMERG
    ILUMINANDO --> BLOQUEADO: EMERG
    BLOQUEADO --> BLOQUEADO: EMERG ou rearme invalido
    BLOQUEADO --> DESLIGADO: novo RESET e AUTO OFF e EMERG solto
```

| Estado | LED branco | LED vermelho | Comportamento |
|---|---|---|---|
| DESLIGADO | 0 | OFF | Aguarda habilitação. |
| MONITORANDO | 0 | OFF | Modo automático ativo; luz ambiente suficiente. |
| ILUMINANDO | PWM 80–255 | OFF | Compensa a baixa luminosidade. |
| BLOQUEADO | 0 | ON | Retém bloqueio mesmo após liberar EMERG. |

**Prioridades:** evento de emergência antes de qualquer outra transição. Fora do bloqueio, AUTO OFF tem prioridade sobre o ADC. Em BLOQUEADO, o rearme exige novo acionamento do botão verde, chave OFF e emergência liberada de modo estável. Se o reset for rejeitado, é necessário soltar e pressionar novamente. Os estados permanecem inalterados quando não há condição de transição. O início com EMERG pressionado também gera bloqueio; a chave ON no início permite operação automática após a primeira passagem do laço.

**Histerese:** L = limiar (inicial 500). O ADC aumenta no escuro. A iluminação liga com ADC ≥ L; desliga com ADC ≤ L − 30. Entre esses limites, permanece no estado anterior, exceto na habilitação inicial, que usa L. O intervalo configurável é 100 a 900.

**PWM:** em ILUMINANDO, `80 + 175 × max(0, ADC − L) / (1023 − L)`, com divisão inteira. Nos demais estados, PWM = 0. A fórmula mantém intensidade mínima na faixa de histerese e aumenta o ciclo de trabalho com a escuridão. Não representa potência luminosa calibrada.

## 7. Organização do firmware e decisões de projeto

- **Arduino Uno:** oferece os recursos exigidos sem necessidade de placa adicional. D2 suporta INT0, D9 PWM e A4/A5 I2C.
- **ADC e LDR:** `analogRead(A0)` retorna valor digital bruto; não é uma medição direta em lux. A leitura é periódica a 50 ms.
- **Interrupção:** `attachInterrupt(digitalPinToInterrupt(PIN_EMERGENCIA), isrEmergencia, FALLING)` registra a ISR. Ela apenas marca `eventoEmergencia` (`volatile`). `consumirEmergencia()` copia e limpa o flag em uma seção crítica curta. A FSM aplica o bloqueio no laço principal. Eventos repetidos são idempotentes, isto é, mantêm o bloqueio; não são contados individualmente.
- **Debounce:** `Entrada::atualizar()` usa o tempo desde a última alteração bruta. Chave e rearme são aceitos após 30 ms estáveis. A emergência é imediata por interrupção; o debounce da liberação evita rearme prematuro.
- **Agendamento:** `loop()` lê GPIO, ADC quando devido, evento, FSM, saídas, serial e LCD quando devido. Subtrações em `uint32_t` tratam a virada de `millis()`. Não há espera por comando completo; RX/TX processam até 16 bytes por passagem cada. O LCD só reescreve linhas alteradas.
- **I2C:** `LiquidCrystal_I2C` aciona LCD1602 no endereço 0x27. A biblioteca usa `Wire`. A inicialização e as transmissões são síncronas e finitas em condições normais, não uma implementação de I2C assíncrono.
- **Serial:** buffers RX de 32 bytes (31 caracteres úteis) e TX de 96 bytes; nenhuma alocação dinâmica explícita. Linha longa é descartada até o terminador; a transmissão consulta `availableForWrite()` antes de escrever. Um comando válido altera o limiar em RAM; a FSM aplica o novo valor na passagem seguinte.
- **Circuito:** resistores limitam a corrente dos LEDs; entradas usam pull-up interno. A chave conecta D4 ao GND na posição ON. Os botões fecham o circuito para GND ao pressionar.

## 8. Comandos seriais

Use 115200 baud e envie uma linha terminada por LF ou CR. Os comandos diferenciam maiúsculas e minúsculas. Envie um comando por vez e aguarde a resposta.

| Comando | Resultado |
|---|---|
| `HELP` | Lista os comandos. |
| `STATUS` | Informa ESTADO, ADC, LIMIAR, PWM e AUTO (0 ou 1). |
| `SET LIMIAR 700` | Altera o limiar para 700, se válido. |
| `SET LIMIAR 400` | Altera o limiar para 400. |
| `SET LIMIAR 999` | Erro, mantém limiar anterior. |
| `XYZ` | Erro de comando inválido. |

Exemplo esperado, não captura de simulação: com LDR escuro a 50 lux, ADC próximo de 633 e modo AUTO habilitado, `STATUS` informa ILUMINANDO para L=500. `SET LIMIAR 700` deve retornar `OK LIMIAR=700` e passar para MONITORANDO, pois ADC ≤ 670. A leitura exata depende da simulação.

## 9. Como executar no Wokwi

1. Acesse https://wokwi.com/projects/new/arduino-uno e faça login se necessário.
2. Na aba `sketch.ino`, substitua todo o conteúdo pelo arquivo homônimo deste repositório.
3. Na aba `diagram.json`, substitua todo o conteúdo pelo arquivo fornecido.
4. Em Library Manager, adicione **LiquidCrystal I2C** (biblioteca com `LiquidCrystal_I2C.h`, construtor endereço/colunas/linhas e método `init()`). O arquivo `libraries.txt` deve conter `LiquidCrystal I2C`. Se a aba já existir, confira seu conteúdo.
5. Inicie a simulação (botão de reprodução). Verifique a compilação; caso haja erro, copie a mensagem integral e corrija a causa antes de avançar.
6. O LDR inicia em 500 lux, chave à esquerda (OFF). O LCD deve mostrar DESLIGADO. Mova a chave à direita (ON); com luz suficiente deve aparecer MONITORANDO.
7. Clique no sensor LDR e ajuste a luminosidade para cerca de 50 lux e depois 10 lux. A luz branca deve acender e aumentar sua intensidade. Volte para 500 lux para apagar.
8. Com o LED branco aceso, pressione EMERG e solte. Verifique BLOQUEADO, branco apagado e vermelho aceso. Pressionar RESET com AUTO ON não deve liberar. Mova AUTO para OFF, aguarde, solte EMERG e pressione RESET novamente; deve voltar a DESLIGADO.
9. Teste os comandos da seção 8 e siga `docs/testes.md`. Registre as observações reais.
10. Salve o projeto em sua conta e copie o link de compartilhamento. Abra em janela anônima para conferir o acesso.

## 10. Validação

Foram compiladas e executadas localmente 29 verificações do próprio `sketch.ino` usando `g++` C++11 e implementações substitutas das APIs Arduino, LCD e serial. O resultado está em [docs/resultados_host.txt](docs/resultados_host.txt); o código dos testes está em `tests/`. Execute `bash tests/run.sh` em Linux ou WSL/Git Bash com g++ disponível.

Essa validação verifica a lógica, e **não** confirma a compilação para ATmega328P, a integração elétrica, temporização real, largura de pulso, biblioteca instalada ou funcionamento do Wokwi. O plano manual em [docs/testes.md](docs/testes.md) precisa ser executado. 

## 11. Limitações conhecidas

- Protótipo de baixa potência; o LED representa a luminária. Não deve acionar diretamente cargas de rede elétrica.
- O botão de emergência é lógico e não substitui circuito físico de segurança, contato normalmente fechado ou relé de segurança certificado. O bloqueio é perdido após desligamento/reinício da placa.
- Não há realimentação óptica automática do LED sobre o LDR no modelo; a luminosidade ambiente é ajustada pelo usuário. Em hardware real, posição do sensor e calibração influenciam a estabilidade.
- O ADC usa unidade bruta de 0 a 1023; não há calibração em lux nem medição de economia de energia.
- Limiar e bloqueio são voláteis; após reinício, limiar retorna a 500.
- Transmissões I2C são síncronas; falhas de barramento físico não são tratadas como sistema tolerante a falhas. Não há garantia de latência de tempo real.
- O monitor serial pressupõe comandos textuais, enviados individualmente; uma inundação de dados pode exceder o buffer UART físico.
- Não há verificação experimental no Wokwi nesta versão; não afirmar funcionamento final antes dos testes.

## 12. Uso de inteligência artificial

Foi utilizada inteligência artificial (ChatGPT, OpenAI) para auxiliar no desenvolvimento do projeto Sistema de Controle Automático de Iluminação com Bloqueio de Emergência, na estruturação do firmware em C/C++, na implementação da máquina de estados, na integração dos sensores e atuadores, no tratamento de interrupções, na comunicação I2C e serial, no planejamento dos testes e na elaboração da documentação técnica. O projeto foi desenvolvido para simulação no Wokwi, utilizando Arduino Uno R3 com o microcontrolador ATmega328P. Cabe ao autor revisar, compreender, interpretar, ajustar, executar, testar e validar o funcionamento do sistema, assumindo integralmente a responsabilidade pelo código, circuito, documentação e demais materiais apresentados.

## 13. Histórico de desenvolvimento

O enunciado exige **histórico de commits feito ao longo do período**, não apenas um commit final, porém não me atentei a esse quesito, pois fiz o projeto em meu Visual Studio e so fui adicionar ao meu github no dia 3011/2026. Com isso criei os commits no Github com as datas e alterações feitas nos respectivos dias, estão descritos nas descrições de cada commit. Segue os aqui tambem o historico:

### - Arquivo sketch.ino:
1. `Esboço inicial para controle automático de iluminação. -> `23/11/2026`.`
2. `Gerenciamento de estado e funcionalidade de LCD. -> `28/11/2026`.`

### - Arquivo README.md:
1. `Adicionando o README: Adicionando um arquivo README com detalhes e instruções do projeto. -> `30/11/2026`.`
2. `Atualização README-> `01/12/2026`.`

### - Arquivo diagram.json:
1. `Configuração inicial do diagrama de circuito. -> `28/11/2026`.`

### - Gravação do Vídeo:
1. `Gravação do Vídeo. -> `29/11/2026`.`

## 14. Referências técnicas consultadas

- Wokwi — [Arduino Uno](https://docs.wokwi.com/parts/wokwi-arduino-uno)
- Wokwi — [Módulo fotoresistor](https://docs.wokwi.com/parts/wokwi-photoresistor-sensor)
- Wokwi — [LCD1602](https://docs.wokwi.com/parts/wokwi-lcd1602)
- Wokwi — [Chave deslizante](https://docs.wokwi.com/parts/wokwi-slide-switch)
- Wokwi — [Pushbutton](https://docs.wokwi.com/parts/wokwi-pushbutton)
- Wokwi — [Formato diagram.json](https://docs.wokwi.com/diagram-format)
- Wokwi — [Bibliotecas Arduino](https://docs.wokwi.com/guides/libraries)
- Wokwi — [Monitor serial](https://docs.wokwi.com/guides/serial-monitor)
- Arduino — [UNO R3](https://docs.arduino.cc/hardware/uno-rev3/)
- Arduino — [attachInterrupt](https://docs.arduino.cc/language-reference/en/functions/external-interrupts/attachInterrupt)
- Arduino — [Referência da linguagem](https://docs.arduino.cc/language-reference/pt/)

## 15. Material de apoio

- [Especificação e explicação do código](docs/especificacao.md)
- [Testes, rastreabilidade e checklist](docs/testes.md)
- [Versionamento e entrega](docs/github.md)
- [Roteiro de vídeo sincronizado](docs/roteiro-video.md)
- [Preparação para defesa](docs/defesa.md)
