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
| Esteira | Motor de passo NEMA 17 + driver TB6600 (1/8 de passo = 1600 pulsos/volta) |
| Desviadores | 7 servos MG90S + PCA9685 (I2C, 0x40) |
| Alimentador | 2 motores de vibração (PC817 + IRFZ44N) |
| Interface | Display OLED 128x64 (I2C, 0x3C), encoder KY-040 e botão de emergência |
| Iluminação | LED com transistor BC337 |

## Ligações (ESP32)

| GPIO | Ligação | GPIO | Ligação |
|---|---|---|---|
| 21 | SDA (I2C) | 22 | SCL (I2C) |
| 26 | PUL+ do TB6600 | 27 | DIR+ do TB6600 |
| 25 | ENA+ do TB6600 | 13 | LED de iluminação |
| 33 | Vibração 1 (PWM) | 14 | Vibração 2 (PWM) |
| 32 | Motor CC reserva (PWM) | 34 | Sensor indutivo |
| 39 | Botão de emergência (NF) | 35 | IR1 |
| 36 | IR2 | 16 | IR3 |
| 17 | IR4 | 18 | Encoder CLK |
| 19 | Encoder DT | 5 | Encoder SW |

Os pinos 34, 35, 36 e 39 são só de entrada e precisam de pull-up externo de 10 kΩ.

Qual IR é o de **entrada** (antes do leitor, obrigatório) e qual é o de **saída** (fim da esteira, opcional) se escolhe em **Ajustes > Sensores IR**. Os pontos **Fechado** e **Aberto** de cada servo ficam em **Ajustes > Servos e desvios**.

### Motor de passo (TB6600)

- PUL+, DIR+ e ENA+ nos GPIO 26, 27 e 25; PUL-, DIR- e ENA- no GND do ESP32.
- Chaves DIP em **1600 pulse/rev** (1/8 de passo) e corrente de acordo com o motor.
- VCC/GND do TB6600 na fonte de 12 a 24 V. O GND da fonte e o GND do ESP32 ficam ligados juntos.
- Motor: uma bobina em A+/A- e a outra em B+/B-. Nunca ligue ou desligue o motor com a fonte ligada.
- O raio do rolo é ajustado no menu **Ajustes > Rolo da esteira** (teste de 1 volta e calibração com régua).

## Como compilar e gravar

1. Instalar o VS Code com a extensão PlatformIO.
2. Abrir esta pasta. As bibliotecas são baixadas sozinhas (ver `platformio.ini`).
3. Gravar: `pio run -t upload`. **Feche o Serial Monitor antes**: ele ocupa a porta COM. Se ficar em "Connecting...", segure o botão BOOT.
4. Monitor serial: `pio device monitor` (115200). Os testes de bancada ficam no menu **Testes** do display.

## Estrutura

Comece a ler por `src/main.cpp` e depois `include/projeto.h`, que lista todas as funções.

```
include/config.h         pinos e números do projeto
include/projeto.h        "índice": as funções de cada arquivo
src/main.cpp             setup() e loop()
src/hardware.cpp         PWM, entradas, servos, esteira e sensor de cor
src/maquina.cpp          ajustes, mm <-> micropassos, calibração, classificação, ciclo, contagem
src/interface.cpp        encoder, display OLED e árvore do menu
src/rede.cpp             Wi-Fi do ESP32 e página de configuração (192.168.4.1)
src/relatorio_nuvem.cpp  envio do relatório (Firebase + gatilho do e-mail), tarefa no núcleo 0
lib/cor_math             matemática da cor
lib/ui_logica            lógica do encoder e do menu
docs/apps_script.gs      script do Google que envia os e-mails
```

## Relatório

1. **Firebase:** o banco fica fechado e o ESP entra com o "segredo do banco". No console do Firebase, abra Configurações do projeto > Contas de serviço > Chaves secretas do banco de dados. Copie o segredo e cole em `FIREBASE_SEGREDO` (config.h) e em `SEGREDO` (apps_script.gs).
2. **Apps Script:** siga o cabeçalho de `docs/apps_script.gs`. Rode `criarGatilhos`, implante como App da Web e cole o endereço `/exec` em `GATILHO_APPS_SCRIPT_URL`.
3. **Página do ESP** (rede `TCC_Separadora`, endereço 192.168.4.1): salve o Wi-Fi com internet e escolha o e-mail. O e-mail fica gravado em `/configuracao/email_destino` e também pode ser trocado direto no console do Firebase.

Quando a separação para (ou quando alguém toca em "Enviar relatório"), o ESP grava a sessão em `/sessoes` e chama o gatilho. O gatilho manda na hora um e-mail com a sessão e o total do mês. O script também envia um resumo semanal (segunda-feira) e um mensal (dia 1º).
