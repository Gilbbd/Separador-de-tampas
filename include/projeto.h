// =====================================================================
//  projeto.h - "índice" do programa: a lista de todas as funções que um
//  arquivo .cpp oferece para os outros usarem, separadas por arquivo.
//
//  Mapa do programa:
//    main.cpp       setup() e loop(): liga tudo e chama cada parte sem parar
//    hardware.cpp   conversa com as peças (motores, servos, sensores, LED)
//    maquina.cpp    o "cérebro": ajustes, calibração, decisão da cor,
//                   ciclo da esteira, contagem e emergência
//    interface.cpp  encoder + display OLED + árvore do menu
//    rede.cpp       Wi-Fi do ESP32 e a página de configuração (192.168.4.1)
//    relatorio_nuvem.cpp  envio do relatório: Firebase + gatilho do e-mail
//    lib/cor_math   contas da cor;  lib/ui_logica  lógica do menu
// =====================================================================
#pragma once
#include <Arduino.h>
#include "config.h"
#include "cor_math.h"

// =====================================================================
//  hardware.cpp - só liga, desliga, lê e escreve. Quem decide é maquina.cpp.
// =====================================================================

// --- Início ---
void hardware_colocar_em_estado_seguro();  // 1ª coisa do setup(): tudo desligado
void hardware_iniciar();                   // configura entradas, PWM, esteira, servos e sensor de cor

// --- Motores de vibração (número 1 ou 2) e motor CC reserva, potência em % (0 a 100) ---
void vibracao_definir_potencia(uint8_t numero_motor, uint8_t potencia_percentual);
uint8_t vibracao_potencia_atual(uint8_t numero_motor);
void motor_cc_definir_potencia(uint8_t potencia_percentual);
uint8_t motor_cc_potencia_atual();
void desligar_todas_saidas_pwm();

// --- LED que ilumina a tampa ---
void led_iluminacao_ligar(bool ligar);
bool led_iluminacao_esta_ligado();

// --- Entradas (já devolvem o SIGNIFICADO: true = tem metal, true = tem tampa...) ---
bool sensor_indutivo_leitura_unica();      // uma leitura só (pode ter ruído)
bool sensor_indutivo_confirma_metal();     // várias leituras seguidas, todas "metal"
bool sensor_ir_ve_tampa(uint8_t numero_sensor);  // sensor IR 1 a 4
bool botao_emergencia_leitura_unica();     // leitura direta do pino
bool botao_emergencia_ativo();             // com trava: dispara na hora, libera devagar
bool encoder_pino_clk();
bool encoder_pino_dt();
bool encoder_botao_apertado();

// --- Servos dos desviadores (placa PCA9685), pulso em microssegundos (500 a 2500) ---
bool servos_estao_prontos();               // tenta iniciar a placa de novo se ela não respondeu
bool servo_mover_para_pulso(uint8_t canal, uint16_t pulso_us);
void servo_soltar(uint8_t canal);          // para de mandar pulso: o servo fica solto

// --- Esteira (motor de passo; os pulsos são gerados pelo hardware do ESP32, com rampa) ---
bool esteira_andar_micropassos(int32_t quantidade_micropassos);  // negativo = para trás
bool esteira_andar_milimetros(float milimetros);
bool esteira_ir_para_posicao(int32_t posicao_micropassos);       // posição absoluta
bool esteira_girar_sem_parar();          // anda para frente até mandar parar
bool esteira_esta_andando();
int32_t esteira_posicao_atual();         // micropassos andados desde que o ESP ligou
void esteira_parar_com_rampa();          // desacelera e para
void esteira_parar_imediatamente();      // para NA HORA e solta o motor (emergência)
void esteira_energizar_motor(bool energizar);
void esteira_definir_velocidade(uint32_t micropassos_por_segundo);
uint32_t esteira_velocidade_atual();

// --- Sensor de cor AS7341 ---
struct LeituraSensorCor
{
    uint16_t canais_f1_a_f8[8];  // F1..F8 = 415, 445, 480, 515, 555, 590, 630 e 680 nm
    uint16_t canal_clear;        // luz total (sem filtro de cor)
    uint16_t canal_infravermelho;
    bool saturou;                // algum canal chegou perto do máximo (luz demais)
};
bool sensor_cor_esta_pronto();   // tenta iniciar de novo se não respondeu
bool sensor_cor_fazer_leitura(LeituraSensorCor& leitura);
bool sensor_cor_definir_ganho(uint8_t indice_ganho);  // 0 a 10 (0,5x a 512x)
uint8_t sensor_cor_indice_ganho();
float sensor_cor_ganho_multiplicador();  // ex.: índice 7 -> 64.0
float sensor_cor_tempo_integracao_ms();

// =====================================================================
//  maquina.cpp
// =====================================================================

// --- Ajustes que o menu muda e que ficam salvos na memória do ESP32 ---
struct AjustesDaMaquina
{
    int32_t limiar_cor_T_vezes_10;          // T × 10 (60 = 6,0): quão parecida a tampa tem que ser
    int32_t velocidade_esteira_mm_s;        // velocidade da esteira separando
    int32_t potencia_vibracao_percentual;   // força do alimentador
    int32_t sensor_ir_entrada;              // qual IR (1 a 4) avisa que a tampa chegou
    int32_t sensor_ir_saida;                // qual IR (1 a 4) fica no fim da esteira; 0 = não usa
    int32_t distancia_ir_entrada_ate_leitor_mm;  // do IR de entrada até o centro do leitor de cor
    int32_t distancia_leitor_ate_fim_mm;    // do leitor até o fim da esteira
    int32_t raio_rolo_decimos_mm;           // raio do rolo da esteira (175 = 17,5 mm)
    int32_t distancia_leitor_ate_desviador_mm[QUANTIDADE_DESVIADORES];
    int32_t pulso_servo_fechado_us[QUANTIDADE_DESVIADORES];  // FECHADO: fora da esteira (tampa passa reto)
    int32_t pulso_servo_aberto_us[QUANTIDADE_DESVIADORES];   // ABERTO: atravessa a esteira (tampa cai na caixa)
    int32_t canal_servo_do_destino[QUANTIDADE_DESVIADORES];  // em qual canal do PCA9685 está o servo
};
extern AjustesDaMaquina ajustes;  // "extern" = a variável existe em maquina.cpp e todos podem usar
void ajustes_restaurar_padrao();
bool ajustes_salvar_na_memoria();
int destino_com_servo_repetido();  // destino que usa o mesmo canal de outro (-1 = nenhum)

// --- Conversão entre micropassos do motor e milímetros de esteira (usa o raio do rolo) ---
float milimetros_por_micropasso();
int32_t milimetros_para_micropassos(float milimetros);
float micropassos_para_milimetros(int32_t micropassos);

// --- Geral ---
void maquina_iniciar();          // carrega ajustes e calibrações da memória
void maquina_loop();             // emergência + ciclo da separação (chamar sem parar)
bool maquina_em_emergencia();
void maquina_parar_tudo();       // para esteira, vibração e separação

// --- Medição de uma tampa (3 leituras -> mediana -> normaliza -> impressão digital) ---
struct MedidaDaTampa
{
    uint16_t contagens_f1_a_f8[8];                                 // mediana das 3 leituras
    float intensidades[cormath::QUANTIDADE_CANAIS];                // contagens normalizadas
    float impressao_digital[cormath::TAMANHO_IMPRESSAO_DIGITAL];   // 8 proporções + ln(brilho)
    float brilho_total;                                            // soma das intensidades (B)
    bool saturou;
};
bool medir_tampa_sob_sensor(MedidaDaTampa& medida);

// --- Calibração das cores ---
bool cor_esta_calibrada(int numero_cor);
void calibracao_comecar(int numero_cor);
int calibracao_amostras_ja_medidas();
bool calibracao_medir_uma_amostra(char* mensagem_para_tela, int tamanho_mensagem);  // true = cor salva
void calibracao_apagar_cor(int numero_cor);

// --- Classificação de uma tampa ---
struct ResultadoDaTampa
{
    int destino;                 // DESTINO_METAL, DESTINO_DA_COR(c) ou DESTINO_INDEFINIDA
    bool tem_metal;
    bool leitura_ok;             // false = o sensor de cor falhou
    cormath::Decisao decisao;
    float distancia_ate_cada_cor[QUANTIDADE_CORES];  // -1 = cor não calibrada
    MedidaDaTampa medida;
    uint32_t tempo_do_ciclo_ms;  // do IR de entrada ver a tampa até a decisão
};
bool classificar_tampa_sob_sensor(ResultadoDaTampa& resultado);  // mede e decide (não mexe na esteira)
const char* texto_do_motivo(int motivo);

// --- Separação ---
void separacao_iniciar();
void separacao_parar();
bool separacao_esta_rodando();
const char* separacao_texto_do_estado();
int separacao_tampas_na_esteira();
const ResultadoDaTampa& ultima_tampa_lida();
bool existe_ultima_tampa();

// --- Contagem para o relatório ---
uint32_t contagem_do_destino(int destino);
uint32_t contagem_total();
uint32_t tempo_medio_do_ciclo_ms();
uint32_t tempo_total_separando_ms();  // soma do tempo com a separação rodando (para a vazão)
uint32_t contagem_chegaram_ao_fim();  // tampas que o IR de saída viu (0 se ele não é usado)
void contagem_zerar();
void relatorio_imprimir_no_serial();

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
void rede_ligar_wifi_do_esp(bool ligar);
bool rede_wifi_do_esp_ligado();
int rede_aparelhos_conectados();
const char* rede_email_escolhido();       // "" se nenhum foi escolhido
int rede_quantidade_emails_salvos();      // e-mails cadastrados na página (lista)
const char* rede_email_da_lista(int indice);
void rede_escolher_email_da_lista(int indice);  // escolhe, salva e manda para o Firebase
int rede_indice_email_escolhido();        // -1 = nenhum
const char* rede_wifi_internet_nome();    // Wi-Fi com internet salvo pela página ("" = nenhum)
const char* rede_wifi_internet_senha();

// =====================================================================
//  relatorio_nuvem.cpp (roda numa tarefa separada, no núcleo 0 do ESP32)
// =====================================================================
void relatorio_nuvem_iniciar();
bool relatorio_nuvem_enviar_sessao();          // false se não deu para pedir o envio
void relatorio_nuvem_avisar_email_mudou();     // grava o novo e-mail no Firebase no próximo contato
void relatorio_nuvem_contagem_foi_zerada();
const char* relatorio_nuvem_situacao();        // "Enviado!", "Erro: permissao"...

// =====================================================================
