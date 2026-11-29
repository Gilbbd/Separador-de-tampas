// =====================================================================
//  config.h - pinos e parâmetros do projeto
//  Os marcados com "(menu)" também podem ser mudados no menu Ajustes.
// =====================================================================
#pragma once
#include <Arduino.h>
#include <math.h>

// =====================================================================
//  1) PINOS (ESP32 DevKit V1, 30 pinos)
//  Evitar 0, 2, 5, 12, 15 (boot) e 6-11 (flash). 34, 35, 36 e 39 são só
//  entrada e usam pull-up externo de 10 kΩ.
// =====================================================================

// --- I2C: AS7341 (0x39), PCA9685 (0x40) e OLED (0x3C) ---
#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22

// --- Motor de passo da esteira (driver MKS TMC2209) ---
#define PIN_STEP 26
#define PIN_DIR  27
#define PIN_EN   25  // ativo em LOW (HIGH = driver desabilitado, motor solto)

// --- Saídas PWM (MOSFET IRFZ44N) ---
#define PIN_PWM_MOTOR_CC 32  // motor CC extra (reserva)
#define PIN_PWM_VIB1     33  // motor de vibração 1 (alimentador)
#define PIN_PWM_VIB2     14  // motor de vibração 2 (dá um pulso curto no boot: aceitável)

// --- Iluminação do AS7341 (LED externo via transistor BC337) ---
#define PIN_LED_AS7341 13

// --- Entradas dos sensores ---
#define PIN_INDUTIVO   34  // indutivo + optoacoplador PC817: LOW = metal
#define PIN_EMERGENCIA 39  // botão de emergência NF para GND + pull-up: HIGH = PARAR

// --- Sensores IR de presença (módulos a 3,3 V). IR1 = entrada da estação de leitura ---
#define PIN_IR1 35  // sem pull-up interno (pull-up externo na placa)
#define PIN_IR2 36  // sem pull-up interno (pull-up externo na placa)
#define PIN_IR3 16  // tem pull-up interno
#define PIN_IR4 17  // tem pull-up interno
#define IR_QTD  4

// --- Encoder KY-040 (menu) ---
#define PIN_ENC_CLK 18
#define PIN_ENC_DT  19
#define PIN_ENC_SW  4

// GPIO 2, 5, 12, 15 e 23 ficam livres na barra de extensão (J22/J23).

// =====================================================================
//  2) SERIAL, I2C E TELA
// =====================================================================
#define SERIAL_BAUD      115200
#define I2C_CLOCK_HZ     100000  // 100 kHz: seguro com fios e pull-ups de 10 kΩ
#define I2C_ADDR_AS7341  0x39
#define I2C_ADDR_PCA9685 0x40
#define I2C_ADDR_OLED    0x3C

// 1 = usa o OLED SSD1306 128x64. 0 = o menu aparece só no Serial Monitor.
#ifndef USAR_OLED 
#define USAR_OLED 1
#endif
#define OLED_LARGURA      128
#define OLED_ALTURA       64
#define UI_ESPELHO_SERIAL 0  // 1 = o menu também aparece no Serial (atrapalha o CSV)

// Encoder e botão
#define ENC_TRANSICOES_POR_CLIQUE 4    // 4 na maioria; se pular 2 itens por clique, use 2
#define ENC_INVERTER              0    // 1 = troca o sentido do giro
#define BTN_DEBOUNCE_MS           30   // tempo estável para aceitar o botão
#define BTN_LONGO_MS              800  // segurar por este tempo = voltar

// =====================================================================
//  3) ENTRADAS: o que significa cada nível lido
// =====================================================================
#define NIVEL_METAL           LOW   // indutivo + PC817 + pull-up: LOW = metal
#define NIVEL_TAMPA_IR        LOW   // IR: LOW = tampa na frente
#define NIVEL_EMERGENCIA      HIGH  // contato NF aberto -> pull-up -> HIGH = PARAR
#define NIVEL_LED_LIGADO      HIGH  // BC337 conduz com HIGH
#define EMERGENCIA_LIBERA_MS  100   // tempo em LOW para liberar a emergência (dispara na hora)
#define INDUTIVO_LEITURAS     5     // leituras seguidas iguais para confirmar metal
#define INDUTIVO_INTERVALO_MS 2

// =====================================================================
//  4) ESTEIRA (motor de passo NEMA 17 + TMC2209)
// =====================================================================
#define PASSOS_POR_VOLTA              200    // motor de 1,8 grau por passo
#define MICROPASSO                    8      // TMC2209 com MS1 e MS2 soltos = 1/8
#define RODA_DIAMETRO_MM              35.0f  // diâmetro do rolo que puxa a esteira
#define STEPPER_VEL_HZ                1600   // velocidade dos testes em micropassos/s (1600 = 1 volta/s)
#define STEPPER_ACEL                  3200   // aceleração em micropassos/s² (rampa suave)
#define STEPPER_ATRASO_ENABLE_US      50     // espera entre habilitar o driver e o 1º pulso
#define STEPPER_ATRASO_DESABILITAR_MS 1000   // parada por 1 s: desabilita o driver (esfria)

// Quanto a esteira anda em um micropasso:
//   uma volta do rolo = π × D milímetros = PASSOS_POR_VOLTA × MICROPASSO micropassos
//   => mm por micropasso = π × D / (PASSOS_POR_VOLTA × MICROPASSO)
//   com D = 35 mm, 200 passos e 1/8: 109,96 mm / 1600 = 0,0687 mm por micropasso
static inline float mm_por_micropasso()
{
    return (float)M_PI * RODA_DIAMETRO_MM / ((float)PASSOS_POR_VOLTA * (float)MICROPASSO);
}
// O inverso: quantos micropassos para andar 'mm' milímetros (arredondado)
static inline int32_t mm_para_micropassos(float mm)
{
    return (int32_t)lroundf(mm / mm_por_micropasso());
}
static inline float micropassos_para_mm(int32_t micropassos)
{
    return (float)micropassos * mm_por_micropasso();
}

// =====================================================================
//  5) SERVOS (PCA9685) E DESTINOS
//  Por padrão o destino k usa o canal k (pode ser trocado no menu).
//  A tampa indefinida não tem servo: segue até o fim da esteira.
// =====================================================================
#define NUM_CORES         6                // cores que podem ser calibradas
#define DEST_METAL        0                // destino das tampas de metal
#define DEST_INDEFINIDA   (NUM_CORES + 1)  // destino de quem não foi reconhecido
#define NUM_DESTINOS      (NUM_CORES + 2)  // metal + cores + indefinida
#define NUM_DESVIADORES   (NUM_CORES + 1)  // destinos que têm servo (metal + cores)
#define DESTINO_DA_COR(c) ((c) + 1)        // cor 0 -> destino 1, cor 1 -> destino 2...

// Nomes que aparecem no OLED, no CSV e na página. Troque à vontade (curtos!).
static const char* const NOMES_DESTINO[NUM_DESTINOS] = {"Metal", "Branca", "Azul",    "Vermelha",
                                                        "Verde", "Preta",  "Amarela", "Indefinida"};

#define SERVOS_QTD              10        // canais 0..9 do PCA9685
#define SERVO_FREQ_HZ           50        // servos usam pulso a cada 20 ms
#define PCA9685_OSC_HZ          27000000  // oscilador interno típico do PCA9685
#define SERVO_US_MIN            500       // limites de segurança do pulso
#define SERVO_US_MAX            2500
#define SERVO_US_CENTRO         1500
#define SERVO_US_REPOUSO_PADRAO 1500  // (menu) desviador fora da esteira
#define SERVO_US_DESVIO_PADRAO  2100  // (menu) desviador atravessado

// =====================================================================
//  6) CICLO DE SEPARAÇÃO NA ESTEIRA (padrões; o menu Ajustes muda e salva)
//
//      alimentador -> [IR1] -> leitor (AS7341 + indutivo) -> desviadores -> fim
//                      |<-ir_leitor->|<---- dist[k] ---->|
// =====================================================================
#define SEP_VEL_MM_S      40   // (menu) velocidade da esteira separando, em mm/s
#define SEP_IR1_LEITOR_MM 30   // (menu) do IR1 até o centro do leitor
#define SEP_DIST_1_MM     120  // (menu) leitor -> 1º desviador (metal)
#define SEP_DIST_ENTRE_MM 60   // (menu) distância entre desviadores
#define SEP_FIM_MM        600  // (menu) leitor -> fim da esteira
#define SEP_ANTES_MM      15   // o desviador abre esta distância ANTES da tampa chegar
#define SEP_DEPOIS_MM     45   // e fecha quando a tampa passou desta distância
#define SEP_ESPACO_MM     70   // distância mínima entre duas tampas (controla o alimentador)
#define SEP_VIB_PCT       60   // (menu) potência da vibração do alimentador
#define SEP_ASSENTAR_MS   150  // espera a tampa parar de balançar antes de ler
#define SEP_FILA_MAX      12   // tampas que podem estar na esteira ao mesmo tempo

// =====================================================================
//  7) SENSOR DE COR AS7341 E CLASSIFICAÇÃO
// =====================================================================
#define SENSOR_ATIME 29
#define SENSOR_ASTEP 599
// Ganho: 0=0,5x 1=1x 2=2x 3=4x 4=8x 5=16x 6=32x 7=64x 8=128x 9=256x 10=512x
#define SENSOR_GANHO_INDICE 7
// Tempo de integração de uma medição: (ATIME+1) × (ASTEP+1) × 2,78 µs = 30 × 600 × 2,78 µs ≈ 50 ms
#define SENSOR_TINT_MS    ((SENSOR_ATIME + 1) * (SENSOR_ASTEP + 1) * 2.78f / 1000.0f)
#define SENSOR_TIMEOUT_MS 400
#define SENSOR_SATURACAO  (0.98f * (SENSOR_ATIME + 1) * (SENSOR_ASTEP + 1))  // 98 % do máximo
#define LED_ESPERA_MS     30  // espera o LED estabilizar antes de medir

#define LEITURAS_POR_TAMPA 3       // leituras do AS7341 por tampa (combinadas pela mediana)
#define CAL_AMOSTRAS       8       // tampas (ou posições) medidas para calibrar uma cor
#define COR_T_X10_PADRAO   60      // (menu) limiar T × 10 (60 = 6,0). Ajustar com tampas reais!
#define COR_MARGEM         1.5f    // a 2ª cor mais próxima precisa estar 1,5× mais longe
#define COR_PISO_PROP      0.004f  // menor σ aceito para as proporções p_i
#define COR_PISO_LNB       0.08f   // menor σ aceito para o brilho ln B

// =====================================================================
//  8) PWM DOS MOTORES (canais LEDC 0, 2 e 4, um timer para cada)
// =====================================================================
#define PWM_FREQ_PADRAO_HZ  1000
#define PWM_FREQ_MIN_HZ     100
#define PWM_FREQ_MAX_HZ     2000
#define PWM_RESOLUCAO_BITS  10  // duty de 0 a 1023
#define LEDC_CANAL_VIB1     0
#define LEDC_CANAL_VIB2     2
#define LEDC_CANAL_MOTOR_CC 4

// =====================================================================
//  9) WI-FI E RELATÓRIO
// =====================================================================
#define WIFI_NOME           "TCC_Separadora"
#define WIFI_SENHA          "tampas2026"  // mínimo de 8 caracteres
#define WIFI_LIGADO_NO_BOOT 1             // (menu) 1 = a rede já sobe ao ligar
#define EMAILS_MAX          5             // e-mails guardados para escolher
#define EMAIL_TAM_MAX       64

// Envio do relatório (email.cpp): ESP32 -> Firebase -> Google Apps Script -> e-mail.
// O ESP manda cada SESSÃO (o que foi separado desde o último envio) para o
// Firebase; o Apps Script (docs/apps_script.gs) soma as sessões e manda um
// e-mail SEMANAL e um MENSAL. O Wi-Fi com internet é escolhido na página.
#define RELATORIO_LIGADO        1  // 0 = desliga todo o envio do relatório
#define RELATORIO_AUTO_AO_PARAR 1  // 1 = envia sozinho quando a separação para
#define FIREBASE_URL     "https://dbtcc-e8f3f-default-rtdb.firebaseio.com"  // Realtime Database
#define FIREBASE_SEGREDO ""        // vazio = regras abertas; senão, o "segredo do banco"
#define PESO_TAMPA_PLASTICO_G 2.2f  // peso médio de 1 tampa plástica comum (pesar 20 e dividir por 20)
#define PESO_TAMPA_METAL_G    2.3f  // peso médio de 1 tampa de metal
#define EMAIL_TIMEOUT_MS      10000  // espera máxima pela resposta do Firebase
#define EMAIL_WIFI_TIMEOUT_MS 15000  // espera máxima para conectar no Wi-Fi com internet
#define EMAIL_PILHA           12288  // memória da tarefa do núcleo 0 (o TLS usa bastante)
