// =====================================================================
//  config.h - TODOS os pinos e números fixos do projeto ficam aqui.
//
//  Como ler este arquivo:
//    - "#define NOME valor" cria um apelido: onde o código escreve NOME,
//      o compilador troca por 'valor'. Mudou aqui, muda no projeto todo.
//    - Os itens marcados com "(menu)" são só o valor PADRÃO: dá para mudar
//      pelo menu do OLED (Ajustes) e o valor novo fica salvo na memória.
// =====================================================================
#pragma once  // garante que este arquivo só seja incluído uma vez por compilação
#include <Arduino.h>

// =====================================================================
//  1) PINOS DO ESP32 (DevKit V1, 30 pinos)
//  Evitamos os pinos 0, 2, 5, 12 e 15 para coisas que atrapalhem o boot,
//  e os pinos 6 a 11 (ligados na memória flash).
//  Os pinos 34, 35, 36 e 39 só funcionam como ENTRADA e não têm pull-up
//  interno: por isso eles usam um resistor de 10 kΩ externo na placa.
// =====================================================================

// --- Barramento I2C: sensor de cor AS7341, placa dos servos PCA9685 e OLED ---
#define PINO_I2C_SDA 21  // fio de dados do I2C
#define PINO_I2C_SCL 22  // fio de clock do I2C

// --- Motor de passo da esteira, driver TB6600 ---
// Ligação do TB6600 (catodo comum): PUL-, DIR- e ENA- no GND do ESP32;
// PUL+, DIR+ e ENA+ nos pinos abaixo.
#define PINO_MOTOR_PASSO_PULSO    26  // PUL+: cada pulso = um micropasso
#define PINO_MOTOR_PASSO_DIRECAO  27  // DIR+: sentido da rotação
#define PINO_MOTOR_PASSO_HABILITA 25  // ENA+: LOW = motor energizado, HIGH = motor solto

// --- Saídas PWM (cada uma liga um MOSFET IRFZ44N) ---
#define PINO_PWM_MOTOR_CC_RESERVA 32  // motor CC extra (reserva, não é usado na separação)
#define PINO_PWM_VIBRACAO_1       33  // motor de vibração 1 do alimentador
#define PINO_PWM_VIBRACAO_2       14  // motor de vibração 2 (dá um pulso curto no boot: aceitável)

// --- LED que ilumina a tampa embaixo do sensor de cor (transistor BC337) ---
#define PINO_LED_ILUMINACAO 13

// --- Entradas dos sensores ---
#define PINO_SENSOR_INDUTIVO  34  // sensor de metal (passa por um optoacoplador PC817)
#define PINO_BOTAO_EMERGENCIA 39  // botão de emergência normalmente fechado (NF)

// --- Sensores infravermelhos (IR) de presença de tampa ---
// Quais deles são o IR de ENTRADA e o de SAÍDA se escolhe no menu (Ajustes > Sensores IR).
#define PINO_SENSOR_IR_1 35  // sem pull-up interno (usa o resistor da placa)
#define PINO_SENSOR_IR_2 36  // sem pull-up interno (usa o resistor da placa)
#define PINO_SENSOR_IR_3 16  // tem pull-up interno
#define PINO_SENSOR_IR_4 17  // tem pull-up interno
#define QUANTIDADE_SENSORES_IR 4

// --- Encoder rotativo KY-040 (o "botão de girar" do menu) ---
#define PINO_ENCODER_CLK   18  // sinal A
#define PINO_ENCODER_DT    19  // sinal B
#define PINO_ENCODER_BOTAO 5   // botão do encoder (apertar)

// =====================================================================
//  2) COMUNICAÇÃO E TELA
// =====================================================================
#define VELOCIDADE_SERIAL        115200  // velocidade do Serial Monitor (bits por segundo)
#define FREQUENCIA_I2C_HZ        100000  // 100 kHz: seguro com fios longos
#define ENDERECO_I2C_SENSOR_COR  0x39    // endereço fixo do AS7341
#define ENDERECO_I2C_SERVOS      0x40    // endereço do PCA9685
#define ENDERECO_I2C_OLED        0x3C    // endereço do display

#define LARGURA_OLED_PIXELS 128
#define ALTURA_OLED_PIXELS  64

// Encoder e botão do menu
#define ENCODER_TRANSICOES_POR_CLIQUE 4    // 4 na maioria; se pular 2 itens por clique, troque para 2
#define ENCODER_INVERTER_SENTIDO      0    // 1 = inverte o sentido do giro
#define BOTAO_TEMPO_ANTIRREPIQUE_MS   30   // o botão precisa ficar estável por este tempo
#define BOTAO_TEMPO_CLIQUE_LONGO_MS   800  // segurar este tempo = "voltar" no menu

// =====================================================================
//  3) SIGNIFICADO DE CADA NÍVEL LIDO NAS ENTRADAS
// =====================================================================
#define NIVEL_QUANDO_TEM_METAL     LOW   // indutivo + PC817 + pull-up: LOW = metal
#define NIVEL_QUANDO_IR_VE_TAMPA   LOW   // módulo IR: LOW = tem tampa na frente
#define NIVEL_QUANDO_EMERGENCIA    HIGH  // botão NF aberto -> pull-up puxa para HIGH = PARAR
#define NIVEL_PARA_LIGAR_LED       HIGH  // o BC337 conduz com HIGH na base

#define EMERGENCIA_TEMPO_PARA_LIBERAR_MS 100  // emergência só é liberada após 100 ms solta
#define INDUTIVO_LEITURAS_PARA_CONFIRMAR 5    // leituras seguidas de "metal" para acreditar
#define INDUTIVO_INTERVALO_ENTRE_LEITURAS_MS 2

// =====================================================================
//  4) ESTEIRA (motor NEMA 17 + driver TB6600)
// =====================================================================
#define MOTOR_PASSOS_POR_VOLTA 200  // motor de 1,8° por passo: 360 / 1,8 = 200 passos
// Divisão de micropasso: TEM que ser igual às chaves DIP do TB6600.
// Com o TB6600 em "1600 pulse/rev" -> 1600 / 200 = 8 (1/8 de passo).
#define MOTOR_DIVISAO_MICROPASSO 8
#define MICROPASSOS_POR_VOLTA_DO_ROLO (MOTOR_PASSOS_POR_VOLTA * MOTOR_DIVISAO_MICROPASSO)  // 1600

// Raio do rolo que puxa a esteira, em DÉCIMOS de milímetro (175 = 17,5 mm). (menu)
// É ele que transforma "micropassos" em "milímetros":
//   uma volta do rolo anda 2 × π × raio milímetros de esteira.
// Use o menu Ajustes > Rolo da esteira para medir e corrigir este valor.
#define RAIO_ROLO_PADRAO_DECIMOS_MM 175
#define RAIO_ROLO_MINIMO_DECIMOS_MM 50   // 5,0 mm  (limites do ajuste no menu)
#define RAIO_ROLO_MAXIMO_DECIMOS_MM 500  // 50,0 mm
// Na calibração pela régua a esteira anda esta distância "teórica"; você mede
// quanto ela andou de verdade e o ESP corrige o raio. Quanto maior, mais preciso.
#define DISTANCIA_CALIBRACAO_ROLO_MM 500

#define ESTEIRA_VELOCIDADE_TESTES_MICROPASSOS_S 3200  // velocidade dos testes (1600 = 1 volta/s)
#define ESTEIRA_ACELERACAO_MICROPASSOS_S2       3200  // rampa de aceleração (partida suave)
#define ESTEIRA_ESPERA_APOS_HABILITAR_US        50    // espera entre energizar o motor e o 1º pulso
#define ESTEIRA_DESLIGA_MOTOR_PARADO_APOS_MS    1000  // parada por 1 s: solta o motor (não esquenta)
#define ESTEIRA_ESPERA_TROCA_DIRECAO_US         20    // o TB6600 precisa de pelo menos 5 µs entre DIR e o pulso

// =====================================================================
//  5) DESTINOS DAS TAMPAS E SERVOS
//  Cada tampa vai para um "destino" (uma caixa). O destino 0 é o metal,
//  os destinos 1 a 6 são as cores e o último é "Indefinida" (não tem
//  servo: segue até cair no fim da esteira).
// =====================================================================
#define QUANTIDADE_CORES        6                           // cores que podem ser calibradas
#define DESTINO_METAL           0                           // número do destino das tampas de metal
#define DESTINO_INDEFINIDA      (QUANTIDADE_CORES + 1)      // destino de quem não foi reconhecido (7)
#define QUANTIDADE_DESTINOS     (QUANTIDADE_CORES + 2)      // metal + 6 cores + indefinida = 8
#define QUANTIDADE_DESVIADORES  (QUANTIDADE_CORES + 1)      // destinos que têm servo: metal + cores = 7
#define DESTINO_DA_COR(numero_cor) ((numero_cor) + 1)      // cor 0 -> destino 1, cor 1 -> destino 2...

// Nome de cada destino (aparece no OLED, no Serial, na página e no relatório). Use nomes curtos!
static const char* const NOME_DO_DESTINO[QUANTIDADE_DESTINOS] = {
    "Metal", "Branca", "Azul", "Vermelha", "Verde", "Preta", "Amarela", "Indefinida"};

#define QUANTIDADE_CANAIS_SERVO   10        // canais 0 a 9 do PCA9685
#define SERVO_FREQUENCIA_HZ       50        // servo recebe um pulso a cada 20 ms (50 Hz)
#define PCA9685_OSCILADOR_HZ      27000000  // frequência do oscilador interno do PCA9685
#define SERVO_PULSO_MINIMO_US     500       // limites de segurança do pulso
#define SERVO_PULSO_MAXIMO_US     2500
#define SERVO_PULSO_CENTRO_US     1500
#define SERVO_PULSO_FECHADO_PADRAO_US 1500  // (menu) desviador FECHADO: fora da esteira, a tampa passa reto
#define SERVO_PULSO_ABERTO_PADRAO_US  2100  // (menu) desviador ABERTO: atravessa a esteira, a tampa cai na caixa

// =====================================================================
//  6) CICLO DE SEPARAÇÃO (valores padrão; o menu Ajustes muda e salva)
//
//   alimentador -> [IR entrada] -> leitor (cor + metal) -> desviadores -> [IR saída] -> fim
//                        |<--- A --->|<--------- B[k] -------->|
//   A = distância do IR de entrada até o centro do leitor
//   B = distância do leitor até o desviador de cada destino
//
//   IR de entrada (obrigatório): avisa que uma tampa chegou, para a esteira
//                 levar a tampa até o leitor e parar.
//   IR de saída (opcional): conta as tampas que chegaram ao fim da esteira.
//                 Só as "Indefinidas" deveriam chegar lá; se chegar mais,
//                 algum desviador não desviou (falha de desvio).
// =====================================================================
#define PADRAO_VELOCIDADE_ESTEIRA_MM_S       40   // (menu) velocidade da esteira separando
#define PADRAO_SENSOR_IR_ENTRADA             1    // (menu) número do IR de entrada (1 a 4)
#define PADRAO_SENSOR_IR_SAIDA               0    // (menu) número do IR de saída (0 = não usa)
#define PADRAO_DISTANCIA_IR_ENTRADA_ATE_LEITOR_MM 30  // (menu) distância A
#define PADRAO_DISTANCIA_ATE_1O_DESVIADOR_MM 120  // (menu) leitor -> 1º desviador (metal)
#define PADRAO_DISTANCIA_ENTRE_DESVIADORES_MM 60  // (menu) espaço entre um desviador e o próximo
#define PADRAO_DISTANCIA_LEITOR_ATE_FIM_MM   600  // (menu) leitor -> fim da esteira
#define PADRAO_POTENCIA_VIBRACAO_PERCENTUAL  60   // (menu) força da vibração do alimentador

#define DESVIADOR_ABRE_ANTES_MM        15   // o desviador abre 15 mm ANTES da tampa chegar
#define DESVIADOR_FECHA_DEPOIS_MM      45   // e fecha quando a tampa passou 45 mm dele
#define ESPACO_MINIMO_ENTRE_TAMPAS_MM  70   // o alimentador só solta outra tampa depois disso
#define TEMPO_TAMPA_ASSENTAR_MS        150  // espera a tampa parar de balançar antes de ler
#define MAXIMO_TAMPAS_NA_ESTEIRA       12   // tamanho da fila de tampas sendo rastreadas
#define IR_SAIDA_IGNORA_REPETICAO_MM   30   // a mesma tampa só conta 1 vez: ignora o IR de saída
                                            // até a esteira andar isto depois de uma contagem

// =====================================================================
//  7) SENSOR DE COR AS7341 E CLASSIFICAÇÃO
// =====================================================================
#define SENSOR_COR_ATIME 29   // junto com ASTEP define o tempo de integração (quanto tempo "olha")
#define SENSOR_COR_ASTEP 599
// Ganho: 0=0,5x 1=1x 2=2x 3=4x 4=8x 5=16x 6=32x 7=64x 8=128x 9=256x 10=512x
#define SENSOR_COR_INDICE_GANHO_PADRAO 7
// Tempo de integração = (ATIME+1) × (ASTEP+1) × 2,78 µs = 30 × 600 × 2,78 µs ≈ 50 ms
#define SENSOR_COR_TEMPO_INTEGRACAO_MS ((SENSOR_COR_ATIME + 1) * (SENSOR_COR_ASTEP + 1) * 2.78f / 1000.0f)
#define SENSOR_COR_TEMPO_LIMITE_MS     400  // desiste da leitura se demorar mais que isso
// Contagem máxima possível = (ATIME+1) × (ASTEP+1). Acima de 98 % disso = "saturou" (luz demais).
#define SENSOR_COR_LIMITE_SATURACAO    (0.98f * (SENSOR_COR_ATIME + 1) * (SENSOR_COR_ASTEP + 1))
#define LED_TEMPO_PARA_ESTABILIZAR_MS  30   // espera a luz do LED firmar antes de medir

#define LEITURAS_POR_TAMPA         3     // lê 3 vezes e usa a mediana (descarta leitura ruim)
#define AMOSTRAS_PARA_CALIBRAR_COR 8     // tampas medidas para "ensinar" uma cor
#define PADRAO_LIMIAR_T_VEZES_10   60    // (menu) limiar T × 10 (60 = 6,0). Ajustar com tampas reais!
#define MARGEM_ENTRE_CORES         1.5f  // a 2ª cor mais parecida tem que estar 1,5× mais longe
#define DESVIO_MINIMO_PROPORCOES   0.004f  // menor σ aceito para as proporções de cada canal
#define DESVIO_MINIMO_BRILHO       0.08f   // menor σ aceito para o brilho (ln B)

// =====================================================================
//  8) PWM DOS MOTORES (periférico LEDC do ESP32)
// =====================================================================
#define PWM_FREQUENCIA_HZ     1000  // 1 kHz
#define PWM_RESOLUCAO_BITS    10    // 10 bits: valor de 0 a 1023
#define CANAL_LEDC_VIBRACAO_1 0     // cada saída usa um canal (e um timer) diferente
#define CANAL_LEDC_VIBRACAO_2 2
#define CANAL_LEDC_MOTOR_CC   4

// =====================================================================
//  9) WI-FI, PÁGINA DE CONFIGURAÇÃO E RELATÓRIO NA NUVEM
// =====================================================================
// Rede que o PRÓPRIO ESP32 cria (o celular conecta nela para abrir a página 192.168.4.1)
#define WIFI_DO_ESP_NOME          "TCC_Separadora"
#define WIFI_DO_ESP_SENHA         "tampas2026"  // mínimo de 8 caracteres
#define WIFI_DO_ESP_LIGA_NO_BOOT  1             // 1 = a rede já sobe quando o ESP liga
#define QUANTIDADE_MAXIMA_EMAILS  5             // e-mails guardados na lista da página
#define TAMANHO_MAXIMO_EMAIL      64

// Caminho do relatório:
//   1) o ESP grava a SESSÃO (o que foi separado) no Firebase, em /sessoes;
//   2) o e-mail de quem recebe fica no Firebase, em /configuracao/email_destino
//      (dá para trocar pela página do ESP OU direto no console do Firebase);
//   3) o ESP chama o "gatilho" (Web App do Google Apps Script), que lê o
//      Firebase e manda o e-mail NA HORA. O Apps Script também manda os
//      resumos semanal e mensal sozinho (docs/apps_script.gs).
#define RELATORIO_ATIVADO              1  // 0 = desliga todo o envio para a nuvem
#define RELATORIO_ENVIAR_AO_PARAR      1  // 1 = envia sozinho quando a separação para
#define FIREBASE_ENDERECO   "https://dbtcc-e8f3f-default-rtdb.firebaseio.com"
// Senha simples combinada com o Apps Script, para ninguém de fora disparar e-mails.
#define GATILHO_CHAVE             "tcc-tampas-2026"

// O segredo do Firebase e o endereço do gatilho ficam no arquivo include/segredos.h,
// que NÃO vai para o GitHub (está no .gitignore). Quem tiver o segredo do banco
// pode apagar tudo nele, por isso ele não pode ficar público.
// "__has_include" = se o arquivo existir, usa; se não existir, fica vazio.
#if __has_include("segredos.h")
#include "segredos.h"
#endif
#ifndef FIREBASE_SEGREDO
#define FIREBASE_SEGREDO ""          // vazio = só funciona com as regras do banco abertas
#endif
#ifndef GATILHO_APPS_SCRIPT_URL
#define GATILHO_APPS_SCRIPT_URL ""   // vazio = só grava no banco, não manda o e-mail na hora
#endif

#define PESO_MEDIO_TAMPA_PLASTICO_G 2.2f  // pesar 20 tampas e dividir por 20
#define PESO_MEDIO_TAMPA_METAL_G    2.3f
#define RELATORIO_TEMPO_LIMITE_RESPOSTA_MS 10000  // espera máxima pela resposta do servidor
#define RELATORIO_TEMPO_LIMITE_WIFI_MS     15000  // espera máxima para conectar no Wi-Fi com internet
#define RELATORIO_MEMORIA_DA_TAREFA        16384  // pilha da tarefa de envio (o HTTPS usa bastante)
