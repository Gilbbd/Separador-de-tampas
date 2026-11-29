// =====================================================================
//  projeto.h - declarações das funções, separadas por arquivo
// =====================================================================
#pragma once // para abrir o arquivo somente uma vez mesmo sendo chamado varias vezes
#include <Arduino.h>
#include "config.h"
#include "cor_math.h"

// =====================================================================
//  hardware.cpp
// =====================================================================

// --- Início ---
void hardware_estado_seguro();  // 1ª linha do setup(): tudo desligado antes de qualquer coisa
void hardware_iniciar();        // configura PWM, entradas, esteira, servos e AS7341

// --- PWM: vibração (canal 1 ou 2) e motor CC, em % (0..100) ---
bool vibracao_definir(uint8_t canal, uint8_t percentual);
bool vibracao_definir_freq(uint8_t canal, uint32_t hz);
uint8_t vibracao_percentual(uint8_t canal);
uint32_t vibracao_freq(uint8_t canal);
void motor_cc_definir(uint8_t percentual);
void motor_cc_definir_freq(uint32_t hz);
uint8_t motor_cc_percentual();
uint32_t motor_cc_freq();
void pwm_parar_todos();

// --- LED de iluminação do AS7341 ---
void led_iluminacao(bool ligado);
bool led_iluminacao_ligado();

// --- Entradas (já devolvem o significado: true = metal, true = tampa...) ---
bool indutivo_bruto();        // uma leitura só
bool metal_confirmado();      // INDUTIVO_LEITURAS leituras seguidas indicando metal
bool ir_presente(uint8_t n);  // sensor IR n (1..4): true = vê uma tampa
bool emergencia_ativa();      // leitura bruta do botão de emergência
bool emergencia_estavel();    // com trava: dispara na hora, libera depois de 100 ms em LOW
bool encoder_clk();
bool encoder_dt();
bool encoder_sw_apertado();

// --- Servos (PCA9685): pulso em microssegundos (500..2500) ---
bool servos_iniciar();  // false se o PCA9685 não responder
bool servos_presente();
bool servos_prontos();  // tenta iniciar de novo se ainda não respondeu
bool servo_escrever_us(uint8_t canal, uint16_t us);
bool servo_desligar(uint8_t canal);  // sem pulso: o servo fica solto
void servos_desligar_todos();
int servo_us_atual(uint8_t canal);  // -1 = sem pulso
void servos_diagnostico(uint8_t canal);

// --- Esteira (motor de passo; pulsos gerados por hardware, com rampa) ---
bool esteira_iniciar();
bool esteira_mover_micropassos(int32_t n);  // relativo; negativo = para trás
bool esteira_mover_mm(float mm);
bool esteira_mover_ate(int32_t posicao);  // absoluto, em micropassos
bool esteira_girar();                     // anda sem parar para frente, na velocidade atual
bool esteira_em_movimento();
int32_t esteira_posicao();        // micropassos desde o boot
void esteira_parar_suave();       // desacelera até parar
void esteira_parar_emergencia();  // para NA HORA e solta o motor
void esteira_habilitar(bool ligado);
void esteira_definir_velocidade(uint32_t micropassos_por_s);
void esteira_definir_aceleracao(uint32_t micropassos_por_s2);
uint32_t esteira_velocidade();
uint32_t esteira_aceleracao();
void esteira_teste_manual(uint32_t n, bool sentido, uint32_t meio_periodo_us);

// --- Sensor de cor AS7341 ---
struct LeituraCrua
{
    uint16_t f[8];   // F1..F8 (415, 445, 480, 515, 555, 590, 630, 680 nm)
    uint16_t clear;  // luz total
    uint16_t nir;    // infravermelho próximo
    bool saturada;   // algum canal visível perto do máximo
};
bool sensor_cor_iniciar();
bool sensor_cor_presente();
bool sensor_cor_pronto();  // tenta iniciar de novo se ainda não respondeu
bool sensor_cor_ler(LeituraCrua& L);
bool sensor_cor_definir_ganho(uint8_t indice);  // 0..10 (0,5x .. 512x)
uint8_t sensor_cor_ganho_indice();
float sensor_cor_ganho_x();  // ganho como multiplicador (ex.: 64.0)
float sensor_cor_tint_ms();  // tempo de integração de uma medição, em ms

// =====================================================================
//  maquina.cpp
// =====================================================================

// --- Ajustes que o menu muda e que ficam salvos na memória (NVS) ---
struct Ajustes
{
    int32_t limiar_t_x10;                  // T × 10
    int32_t vel_mm_s;                      // velocidade da esteira separando
    int32_t vib_pct;                       // potência do alimentador (vibração 1 e 2)
    int32_t ir_leitor_mm;                  // IR1 -> leitor
    int32_t fim_mm;                        // leitor -> fim da esteira
    int32_t dist_mm[NUM_DESVIADORES];      // leitor -> desviador de cada destino
    int32_t us_repouso[NUM_DESVIADORES];   // pulso do servo com o desviador aberto (fora)
    int32_t us_desvio[NUM_DESVIADORES];    // pulso do servo com o desviador atravessado
    int32_t servo_canal[NUM_DESVIADORES];  // canal do PCA9685 (0..9) onde está o servo de cada destino
};
extern Ajustes ajustes;
void ajustes_padrao();
bool ajustes_salvar();
int servo_repetido();  // destino que usa o mesmo servo de outro (-1 = nenhum)

void maquina_iniciar();  // carrega ajustes e calibrações da memória
void maquina_loop();     // emergência + ciclo de separação (chamar sempre)
bool maquina_em_emergencia();
void maquina_parar_tudo();  // para esteira, PWM e a separação

// --- Medição de uma tampa (3 leituras -> mediana -> normaliza -> z) ---
struct Medida
{
    uint16_t f[8];                 // contagens (mediana das 3 leituras)
    float I[cormath::NUM_CANAIS];  // contagens normalizadas: I = C / (ganho × t_int)
    float z[cormath::NUM_COMP];    // p1..p8 e ln B
    float B;                       // brilho total
    bool saturada;
};
bool medir_tampa(Medida& m);

// --- Calibração das cores ---
bool cor_calibrada(int cor);
const cormath::Modelo& modelo_da_cor(int cor);
void calibracao_comecar(int cor);
int calibracao_amostras();                  // quantas já foram medidas
bool calibracao_medir(char* msg, int tam);  // mede uma amostra; true quando a cor foi salva
void calibracao_apagar(int cor);

// --- Classificação ---
struct Resultado
{
    int destino;  // DEST_METAL, DESTINO_DA_COR(c) ou DEST_INDEFINIDA
    bool metal;
    bool leitura_ok;
    cormath::Decisao decisao;
    float dist[NUM_CORES];  // distância D até cada cor (-1 = não calibrada)
    Medida medida;
    uint32_t ciclo_ms;  // tempo do IR1 até a decisão
};
bool classificar_tampa(Resultado& r);  // mede e decide (não mexe na esteira)
const char* motivo_texto(int motivo);

// --- Separação ---
void separacao_iniciar();
void separacao_parar();
bool separacao_rodando();
const char* separacao_estado_texto();
int separacao_tampas_na_esteira();
const Resultado& ultima_tampa();
bool existe_ultima_tampa();

// --- Contagem (relatório) ---
uint32_t contagem(int destino);
uint32_t contagem_total();
uint32_t ciclo_medio_ms();
uint32_t separacao_tempo_ms();  // tempo total com a separação rodando (para a vazão)
void contagem_zerar();
void relatorio_imprimir();  // relatório no Serial

// =====================================================================
//  interface.cpp
// =====================================================================
void interface_iniciar();
void interface_loop();

// =====================================================================
//  rede.cpp
// =====================================================================
void rede_iniciar();
void rede_loop();
void rede_ligar(bool ligar);
bool rede_ligada();
int rede_clientes();             // aparelhos conectados na rede do ESP
const char* rede_email_atual();  // "" se nenhum foi escolhido
const char* rede_internet_nome();   // Wi-Fi com internet salvo pela página ("" = nenhum)
const char* rede_internet_senha();

// =====================================================================
//  email.cpp (tarefa do FreeRTOS no núcleo 0)
// =====================================================================
void email_iniciar();
bool email_enviar_relatorio();  // monta a sessão em JSON e pede o envio (false se já está enviando)
bool email_ocupado();
void email_contagem_zerada();  // a contagem foi zerada: o que já foi enviado volta a 0
const char* email_situacao();  // "Enviado!", "Erro: login"...

// =====================================================================
//  bancada.cpp
// =====================================================================
void bancada_iniciar();
void bancada_loop();
