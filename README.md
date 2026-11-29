# Máquina separadora de tampas plásticas

TCC do Curso Técnico em Eletrônica Integrado ao Ensino Médio, ETE Monteiro Lobato (CIMOL), 2026.

**Autores:** Gabriel Ricardo Haag Gil e Laura Rafaely Barboza dos Santos
**Orientador:** Prof. Tiago Ulrich

A máquina separa tampas plásticas de garrafa por cor, usando o sensor espectral AS7341, e retira as tampas de metal com um sensor indutivo. As tampas andam numa esteira com motor de passo, e servos desviam cada uma para a caixa do seu destino. O relatório da separação é enviado pela internet (Firebase + Google Apps Script).

## Hardware

| Parte | Componente |
|---|---|
| Microcontrolador | ESP32 DevKit V1 (30 pinos) |
| Sensor de cor | AS7341 (I2C, 0x39) |
| Sensor de metal | Indutivo LJ30A3 (12 V), ligado por optoacoplador PC817 |
| Chegada da tampa | 4 sensores IR |
| Esteira | Motor de passo NEMA 17 + driver TMC2209 (1/8 de passo) |
| Desviadores | 7 servos MG90S + PCA9685 (I2C, 0x40) |
| Alimentador | 2 motores de vibração (PC817 + IRFZ44N) |
| Interface | Display OLED 128x64 (I2C, 0x3C), encoder KY-040 e botão de emergência |
| Iluminação | LED com transistor BC337 |

## Ligações (ESP32)

| GPIO | Ligação | GPIO | Ligação |
|---|---|---|---|
| 21 | SDA (I2C) | 22 | SCL (I2C) |
| 26 | STEP do TMC2209 | 27 | DIR do TMC2209 |
| 25 | EN do TMC2209 | 13 | LED de iluminação |
| 33 | Vibração 1 (PWM) | 14 | Vibração 2 (PWM) |
| 32 | Motor CC reserva (PWM) | 34 | Sensor indutivo |
| 39 | Botão de emergência (NF) | 35 | IR1 |
| 36 | IR2 | 16 | IR3 |
| 17 | IR4 | 18 | Encoder CLK |
| 19 | Encoder DT | 4 | Encoder SW |

Os pinos 34, 35, 36 e 39 são só de entrada e precisam de pull-up externo de 10 kΩ.

### Motor de passo (TMC2209)

- EN, STEP e DIR nos GPIO 25, 26 e 27; VDD no 3V3 e GND no GND do ESP32.
- VM no +12 V e GND no GND da fonte, com um capacitor de 100 µF perto do driver.
- O GND da fonte e o GND do ESP32 devem estar ligados juntos.
- MS1 e MS2 soltos (1/8 de passo).
- Motor: uma bobina em 1A/1B e a outra em 2A/2B (os pares têm poucos ohms entre si).
- Nunca ligar ou desligar o motor com a fonte ligada.

## Como compilar e gravar

1. Instalar o VS Code com a extensão PlatformIO.
2. Abrir esta pasta. As bibliotecas são baixadas sozinhas (ver `platformio.ini`).
3. Gravar: `pio run -t upload` (se ficar em "Connecting...", segurar o botão BOOT).
4. Monitor serial: `pio device monitor` (115200). O comando `ajuda` lista os testes de bancada.

## Estrutura

```
include/config.h      pinos e parâmetros
include/projeto.h     declarações das funções
src/main.cpp          setup() e loop()
src/hardware.cpp      PWM, entradas, servos, esteira e sensor de cor
src/maquina.cpp       calibração, classificação, ciclo da esteira e contagem
src/interface.cpp     encoder, display OLED e menu
src/rede.cpp          Wi-Fi do ESP32 e página de configuração
src/email.cpp         envio do relatório (tarefa do FreeRTOS no núcleo 0)
src/bancada.cpp       comandos de teste pelo Serial Monitor
lib/cor_math          matemática da cor (normalização, distância e decisão)
lib/ui_logica         lógica do encoder e do menu
docs/apps_script.gs   script do Google que envia os relatórios por e-mail
```

## Relatório

Quando a separação para, o ESP32 grava uma sessão no Firebase Realtime Database (`/sessoes`), com a quantidade e o peso de cada cor, do metal e das descartadas, e o tempo de operação. O script `docs/apps_script.gs`, instalado em script.google.com com a função `criarGatilhos`, soma as sessões e envia um relatório semanal (segunda-feira) e um mensal (dia 1º). As opções ficam no `config.h` (`RELATORIO_LIGADO`, `RELATORIO_AUTO_AO_PARAR`, `FIREBASE_URL`).
