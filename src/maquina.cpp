// =====================================================================
//  maquina.cpp - o "cérebro" da separadora
//    1) ajustes salvos na memória      5) ciclo da separação na esteira
//    2) conversão mm <-> micropassos   6) contagem para o relatório
//    3) medição e calibração da cor    7) emergência, início e loop
//    4) classificação de uma tampa
// =====================================================================
#include "projeto.h"
#include <Preferences.h>  // memória NVS do ESP32 (não se apaga ao desligar)

using namespace cormath;

// =====================================================================
//  1) AJUSTES SALVOS NA MEMÓRIA (NVS)
// =====================================================================
AjustesDaMaquina ajustes;  // a variável com todos os ajustes (o projeto.h avisa os outros arquivos)

static Preferences memoria_permanente;
static const char* NOME_PASTA_NA_MEMORIA = "tcc";  // "pasta" onde os dados da máquina ficam guardados
// Número da "versão" do formato dos ajustes. Se a struct AjustesDaMaquina mudar,
// aumente este número: o ESP vai ignorar o que estava salvo no formato antigo.
static const uint32_t VERSAO_DOS_AJUSTES = 4;  // 4 = ganhou a escolha dos sensores IR

void ajustes_restaurar_padrao()
{
    ajustes.limiar_cor_T_vezes_10 = PADRAO_LIMIAR_T_VEZES_10;
    ajustes.velocidade_esteira_mm_s = PADRAO_VELOCIDADE_ESTEIRA_MM_S;
    ajustes.potencia_vibracao_percentual = PADRAO_POTENCIA_VIBRACAO_PERCENTUAL;
    ajustes.sensor_ir_entrada = PADRAO_SENSOR_IR_ENTRADA;
    ajustes.sensor_ir_saida = PADRAO_SENSOR_IR_SAIDA;
    ajustes.distancia_ir_entrada_ate_leitor_mm = PADRAO_DISTANCIA_IR_ENTRADA_ATE_LEITOR_MM;
    ajustes.distancia_leitor_ate_fim_mm = PADRAO_DISTANCIA_LEITOR_ATE_FIM_MM;
    ajustes.raio_rolo_decimos_mm = RAIO_ROLO_PADRAO_DECIMOS_MM;
    for (int destino = 0; destino < QUANTIDADE_DESVIADORES; destino++)
    {
        // Desviadores igualmente espaçados: o 1º (metal) a 120 mm, os outros a cada 60 mm
        ajustes.distancia_leitor_ate_desviador_mm[destino] =
            PADRAO_DISTANCIA_ATE_1O_DESVIADOR_MM + destino * PADRAO_DISTANCIA_ENTRE_DESVIADORES_MM;
        ajustes.pulso_servo_fechado_us[destino] = SERVO_PULSO_FECHADO_PADRAO_US;
        ajustes.pulso_servo_aberto_us[destino] = SERVO_PULSO_ABERTO_PADRAO_US;
        ajustes.canal_servo_do_destino[destino] = destino;  // padrão: destino 0 no canal 0, destino 1 no 1...
    }
}

// Dois destinos no mesmo canal brigariam pelo mesmo servo (um abre, o outro fecha).
// Compara todos os pares e devolve o segundo destino do primeiro par repetido.
int destino_com_servo_repetido()
{
    for (int destino_a = 0; destino_a < QUANTIDADE_DESVIADORES; destino_a++)
    {
        for (int destino_b = destino_a + 1; destino_b < QUANTIDADE_DESVIADORES; destino_b++)
        {
            if (ajustes.canal_servo_do_destino[destino_a] == ajustes.canal_servo_do_destino[destino_b])
            {
                return destino_b;
            }
        }
    }
    return -1;  // nenhum repetido
}

bool ajustes_salvar_na_memoria()
{
    memoria_permanente.begin(NOME_PASTA_NA_MEMORIA, false);  // false = vai escrever
    memoria_permanente.putUInt("aj_versao", VERSAO_DOS_AJUSTES);
    // Grava a struct inteira de uma vez, como um bloco de bytes
    const size_t bytes_gravados = memoria_permanente.putBytes("ajustes", &ajustes, sizeof(ajustes));
    memoria_permanente.end();
    return bytes_gravados == sizeof(ajustes);
}

static void ajustes_carregar_da_memoria()
{
    ajustes_restaurar_padrao();  // se não houver nada salvo (ou for de outra versão), fica o padrão
    memoria_permanente.begin(NOME_PASTA_NA_MEMORIA, true);  // true = só leitura
    const bool versao_certa = memoria_permanente.getUInt("aj_versao", 0) == VERSAO_DOS_AJUSTES;
    const bool tamanho_certo = memoria_permanente.getBytesLength("ajustes") == sizeof(ajustes);
    if (versao_certa && tamanho_certo)
    {
        memoria_permanente.getBytes("ajustes", &ajustes, sizeof(ajustes));
    }
    memoria_permanente.end();
}

// =====================================================================
//  2) CONVERSÃO ENTRE MICROPASSOS DO MOTOR E MILÍMETROS DE ESTEIRA
//
//  Uma volta do rolo anda o comprimento da circunferência: 2 × π × raio.
//  Uma volta do rolo também é MICROPASSOS_POR_VOLTA_DO_ROLO micropassos (1600).
//  Então:  mm por micropasso = 2 × π × raio / 1600
//  Ex.: raio 17,5 mm -> 2 × 3,1416 × 17,5 / 1600 = 0,0687 mm por micropasso
// =====================================================================
float milimetros_por_micropasso()
{
    const float raio_mm = ajustes.raio_rolo_decimos_mm / 10.0f;  // 175 décimos -> 17,5 mm
    const float comprimento_uma_volta_mm = 2.0f * (float)PI * raio_mm;
    return comprimento_uma_volta_mm / (float)MICROPASSOS_POR_VOLTA_DO_ROLO;
}

int32_t milimetros_para_micropassos(float milimetros)
{
    return (int32_t)lroundf(milimetros / milimetros_por_micropasso());  // arredonda para o inteiro mais perto
}

float micropassos_para_milimetros(int32_t micropassos)
{
    return (float)micropassos * milimetros_por_micropasso();
}

// =====================================================================
//  3a) MEDIÇÃO DE UMA TAMPA
// =====================================================================
bool medir_tampa_sob_sensor(MedidaDaTampa& medida)
{
    if (!sensor_cor_esta_pronto())
    {
        return false;
    }

    // Liga o LED (se estava apagado) e espera a luz estabilizar
    const bool led_ja_estava_ligado = led_iluminacao_esta_ligado();
    if (!led_ja_estava_ligado)
    {
        led_iluminacao_ligar(true);
        delay(LED_TEMPO_PARA_ESTABILIZAR_MS);
    }

    // Faz LEITURAS_POR_TAMPA leituras seguidas (cerca de 50 ms cada)
    LeituraSensorCor leituras[LEITURAS_POR_TAMPA];
    bool todas_leituras_ok = true;
    for (int numero_leitura = 0; numero_leitura < LEITURAS_POR_TAMPA && todas_leituras_ok; numero_leitura++)
    {
        todas_leituras_ok = sensor_cor_fazer_leitura(leituras[numero_leitura]);
    }
    if (!led_ja_estava_ligado)
    {
        led_iluminacao_ligar(false);  // devolve o LED como estava
    }
    if (!todas_leituras_ok)
    {
        return false;
    }

    // Para cada canal: fica a MEDIANA das leituras (uma leitura ruim não estraga o resultado)
    // e normaliza (divide pelo ganho e pelo tempo), para não depender da configuração.
    for (int canal = 0; canal < QUANTIDADE_CANAIS; canal++)
    {
        float valores_do_canal[LEITURAS_POR_TAMPA];
        for (int numero_leitura = 0; numero_leitura < LEITURAS_POR_TAMPA; numero_leitura++)
        {
            valores_do_canal[numero_leitura] = leituras[numero_leitura].canais_f1_a_f8[canal];
        }
        const float contagem_mediana = mediana(valores_do_canal, LEITURAS_POR_TAMPA);
        medida.contagens_f1_a_f8[canal] = (uint16_t)contagem_mediana;
        medida.intensidades[canal] =
            normalizar(contagem_mediana, sensor_cor_ganho_multiplicador(), sensor_cor_tempo_integracao_ms());
    }
    // Se qualquer leitura saturou, a medida inteira fica marcada como saturada
    medida.saturou = false;
    for (int numero_leitura = 0; numero_leitura < LEITURAS_POR_TAMPA; numero_leitura++)
    {
        medida.saturou = medida.saturou || leituras[numero_leitura].saturou;
    }

    // Impressão digital da cor: 8 proporções + ln(brilho)
    const bool calculou = calcular_impressao_digital(medida.intensidades, medida.impressao_digital);
    // O último número é ln(B); exp() desfaz o logaritmo e devolve o brilho B
    medida.brilho_total = calculou ? expf(medida.impressao_digital[QUANTIDADE_CANAIS]) : 0.0f;
    return calculou;
}

// =====================================================================
//  3b) CALIBRAÇÃO DAS CORES
//  Mede AMOSTRAS_PARA_CALIBRAR_COR tampas de uma cor e cria o "modelo" dela.
// =====================================================================
static ModeloDaCor modelos_das_cores[QUANTIDADE_CORES];
static int cor_sendo_calibrada = -1;      // -1 = nenhuma calibração em andamento
static int amostras_ja_medidas = 0;
static float amostras_medidas[AMOSTRAS_PARA_CALIBRAR_COR][TAMANHO_IMPRESSAO_DIGITAL];

// Nome da "gaveta" de cada cor na memória: "cor0", "cor1"...
static void montar_nome_na_memoria(int numero_cor, char* nome_saida)
{
    snprintf(nome_saida, 8, "cor%d", numero_cor);
}

static void modelos_carregar_da_memoria()
{
    char nome_na_memoria[8];
    memoria_permanente.begin(NOME_PASTA_NA_MEMORIA, true);
    for (int cor = 0; cor < QUANTIDADE_CORES; cor++)
    {
        modelos_das_cores[cor].valido = false;
        montar_nome_na_memoria(cor, nome_na_memoria);
        if (memoria_permanente.getBytesLength(nome_na_memoria) == sizeof(ModeloDaCor))
        {
            memoria_permanente.getBytes(nome_na_memoria, &modelos_das_cores[cor], sizeof(ModeloDaCor));
        }
    }
    memoria_permanente.end();
}

static bool modelo_salvar_na_memoria(int numero_cor)
{
    char nome_na_memoria[8];
    montar_nome_na_memoria(numero_cor, nome_na_memoria);
    memoria_permanente.begin(NOME_PASTA_NA_MEMORIA, false);
    const size_t bytes_gravados =
        memoria_permanente.putBytes(nome_na_memoria, &modelos_das_cores[numero_cor], sizeof(ModeloDaCor));
    memoria_permanente.end();
    return bytes_gravados == sizeof(ModeloDaCor);
}

bool cor_esta_calibrada(int numero_cor)
{
    return numero_cor >= 0 && numero_cor < QUANTIDADE_CORES && modelos_das_cores[numero_cor].valido;
}

void calibracao_comecar(int numero_cor)
{
    cor_sendo_calibrada = numero_cor;
    amostras_ja_medidas = 0;
}

int calibracao_amostras_ja_medidas()
{
    return amostras_ja_medidas;
}

// Mede UMA amostra. Quando completar todas, calcula o modelo, salva e devolve true.
bool calibracao_medir_uma_amostra(char* mensagem_para_tela, int tamanho_mensagem)
{
    if (cor_sendo_calibrada < 0 || cor_sendo_calibrada >= QUANTIDADE_CORES)
    {
        snprintf(mensagem_para_tela, tamanho_mensagem, "Cor invalida");
        return false;
    }
    if (amostras_ja_medidas >= AMOSTRAS_PARA_CALIBRAR_COR)
    {
        amostras_ja_medidas = 0;  // já tinha terminado: um clique novo recomeça a calibração
    }

    MedidaDaTampa medida;
    if (!medir_tampa_sob_sensor(medida))
    {
        snprintf(mensagem_para_tela, tamanho_mensagem, "Falha na leitura");
        return false;
    }
    if (medida.saturou)
    {
        snprintf(mensagem_para_tela, tamanho_mensagem, "Saturou: baixe ganho");
        return false;  // amostra saturada não serve: não conta
    }
    // Guarda a impressão digital desta amostra
    memcpy(amostras_medidas[amostras_ja_medidas], medida.impressao_digital, sizeof(medida.impressao_digital));
    amostras_ja_medidas++;
    if (amostras_ja_medidas < AMOSTRAS_PARA_CALIBRAR_COR)
    {
        snprintf(mensagem_para_tela, tamanho_mensagem, "Ok! brilho B=%.0f", medida.brilho_total);
        return false;  // ainda faltam amostras
    }

    // Completou todas as amostras: calcula o modelo (valor típico e variação)
    ModeloDaCor modelo_novo;
    if (!calibrar_modelo(amostras_medidas, amostras_ja_medidas, DESVIO_MINIMO_PROPORCOES, DESVIO_MINIMO_BRILHO,
                         modelo_novo))
    {
        snprintf(mensagem_para_tela, tamanho_mensagem, "Erro no calculo");
        return false;
    }
    modelos_das_cores[cor_sendo_calibrada] = modelo_novo;
    const bool salvou = modelo_salvar_na_memoria(cor_sendo_calibrada);
    snprintf(mensagem_para_tela, tamanho_mensagem, salvou ? "SALVA na memoria!" : "Erro ao salvar");
    return true;
}

void calibracao_apagar_cor(int numero_cor)
{
    if (numero_cor < 0 || numero_cor >= QUANTIDADE_CORES)
    {
        return;
    }
    char nome_na_memoria[8];
    montar_nome_na_memoria(numero_cor, nome_na_memoria);
    modelos_das_cores[numero_cor].valido = false;
    memoria_permanente.begin(NOME_PASTA_NA_MEMORIA, false);
    memoria_permanente.remove(nome_na_memoria);
    memoria_permanente.end();
}

// =====================================================================
//  4) CLASSIFICAÇÃO
//  Metal tem prioridade. Se não for metal, decide a cor pela distância.
// =====================================================================
bool classificar_tampa_sob_sensor(ResultadoDaTampa& resultado)
{
    memset(&resultado, 0, sizeof(resultado));  // começa tudo zerado
    resultado.tem_metal = sensor_indutivo_confirma_metal();
    resultado.leitura_ok = medir_tampa_sob_sensor(resultado.medida);
    if (resultado.leitura_ok)
    {
        const float limiar_T = ajustes.limiar_cor_T_vezes_10 / 10.0f;  // 60 -> 6,0
        resultado.decisao = decidir_cor(modelos_das_cores, QUANTIDADE_CORES, resultado.medida.impressao_digital,
                                        limiar_T, MARGEM_ENTRE_CORES, resultado.distancia_ate_cada_cor);
    }
    else
    {
        // Leitura falhou: preenche como "nenhuma cor"
        resultado.decisao.cor_aceita = -1;
        resultado.decisao.cor_mais_parecida = -1;
        resultado.decisao.menor_distancia = 1e30f;
        resultado.decisao.segunda_distancia = 1e30f;
        resultado.decisao.motivo = MOTIVO_SEM_CALIBRACAO;
        for (int cor = 0; cor < QUANTIDADE_CORES; cor++)
        {
            resultado.distancia_ate_cada_cor[cor] = -1.0f;
        }
    }

    // Escolhe o destino: metal > cor reconhecida > indefinida
    if (resultado.tem_metal)
    {
        resultado.destino = DESTINO_METAL;
    }
    else if (resultado.decisao.cor_aceita >= 0)
    {
        resultado.destino = DESTINO_DA_COR(resultado.decisao.cor_aceita);
    }
    else
    {
        resultado.destino = DESTINO_INDEFINIDA;
    }
    return resultado.leitura_ok;
}

const char* texto_do_motivo(int motivo)
{
    switch (motivo)
    {
        case MOTIVO_COR_ACEITA:
            return "aceita";
        case MOTIVO_SEM_CALIBRACAO:
            return "sem calibracao";
        case MOTIVO_LONGE_DE_TODAS:
            return "longe (D>T)";
        case MOTIVO_AMBIGUA:
            return "ambigua";
        default:
            return "?";
    }
}

// =====================================================================
//  5) CICLO DA SEPARAÇÃO (máquina de estados)
//
//   ESPERANDO_TAMPA --(IR de entrada viu a tampa)--> LEVANDO_AO_LEITOR
//   LEVANDO_AO_LEITOR --(esteira parou)--> ASSENTANDO
//   ASSENTANDO --(passou o tempo: mede e decide)--> ESPERANDO_TAMPA
//
//  Rastreamento: quando a tampa é lida, guardamos a POSIÇÃO DO MOTOR naquele
//  momento. Depois, a distância que ela andou é:
//     andou_mm = (posição_agora - posição_na_leitura) × mm_por_micropasso
//  Quando andou_mm chega perto da distância do desviador dela, ele abre.
// =====================================================================
enum EstadoDaSeparacao
{
    SEPARACAO_PARADA,
    SEPARACAO_ESPERANDO_TAMPA,
    SEPARACAO_LEVANDO_AO_LEITOR,
    SEPARACAO_ASSENTANDO
};

struct TampaNaEsteira
{
    int32_t posicao_motor_na_leitura;  // posição do motor (micropassos) quando a tampa foi lida
    uint8_t destino;                   // para onde ela vai
};

static int estado_separacao = SEPARACAO_PARADA;
static TampaNaEsteira fila_de_tampas[MAXIMO_TAMPAS_NA_ESTEIRA];
static int quantidade_na_fila = 0;
static bool desviador_esta_aberto[QUANTIDADE_DESVIADORES];
static bool alimentador_esta_ligado = false;
static int32_t posicao_motor_ultima_leitura = 0;
static bool ir_entrada_via_tampa_antes = false;              // para perceber a "chegada" (borda)
static uint32_t momento_ir_entrada_viu_tampa_ms = 0;
static bool ir_saida_via_tampa_antes = false;
static int32_t posicao_motor_ultima_contagem_saida = 0;  // para não contar a mesma tampa duas vezes
static uint32_t contagem_fim_da_esteira = 0;              // tampas que o IR de saída viu
static uint32_t momento_esteira_parou_ms = 0;
static uint32_t velocidade_dos_testes = ESTEIRA_VELOCIDADE_TESTES_MICROPASSOS_S;  // restaurada ao parar

static ResultadoDaTampa ultima_tampa;
static bool tem_ultima_tampa = false;

// Contagem por destino (vai para o relatório)
static uint32_t contagem_por_destino[QUANTIDADE_DESTINOS];
static uint32_t soma_dos_tempos_de_ciclo_ms = 0;
static uint32_t tempo_acumulado_separando_ms = 0;  // soma de todas as vezes que a separação rodou
static uint32_t momento_inicio_separacao_ms = 0;

static void alimentador_ligar(bool ligar)
{
    if (ligar == alimentador_esta_ligado)
    {
        return;  // já está assim: não precisa mexer
    }
    alimentador_esta_ligado = ligar;
    const uint8_t potencia = ligar ? (uint8_t)ajustes.potencia_vibracao_percentual : 0;
    vibracao_definir_potencia(1, potencia);
    vibracao_definir_potencia(2, potencia);
}

// abrir = true: ABERTO (atravessa a esteira, a tampa cai na caixa)
// abrir = false: FECHADO (fora da esteira, a tampa passa reto)
static void desviador_posicionar(int destino, bool abrir)
{
    desviador_esta_aberto[destino] = abrir;
    const uint8_t canal = (uint8_t)ajustes.canal_servo_do_destino[destino];
    const int32_t pulso = abrir ? ajustes.pulso_servo_aberto_us[destino] : ajustes.pulso_servo_fechado_us[destino];
    servo_mover_para_pulso(canal, (uint16_t)pulso);
}

// Linhas "CSV;" no Serial: copiando para uma planilha dá para analisar os testes
static void imprimir_cabecalho_csv()
{
    Serial.print("CSV;tempo_ms;metal");
    for (int canal = 1; canal <= 8; canal++)
    {
        Serial.printf(";F%d", canal);
    }
    Serial.print(";brilho");
    for (int cor = 0; cor < QUANTIDADE_CORES; cor++)
    {
        Serial.printf(";D_%s", NOME_DO_DESTINO[DESTINO_DA_COR(cor)]);
    }
    Serial.println(";destino;motivo;ciclo_ms");
}

static void imprimir_linha_csv(const ResultadoDaTampa& resultado)
{
    Serial.printf("CSV;%lu;%d", (unsigned long)millis(), resultado.tem_metal ? 1 : 0);
    for (int canal = 0; canal < 8; canal++)
    {
        Serial.printf(";%u", resultado.medida.contagens_f1_a_f8[canal]);
    }
    Serial.printf(";%.2f", resultado.medida.brilho_total);
    for (int cor = 0; cor < QUANTIDADE_CORES; cor++)
    {
        Serial.printf(";%.2f", resultado.distancia_ate_cada_cor[cor]);
    }
    Serial.printf(";%s;%s;%lu\n", NOME_DO_DESTINO[resultado.destino],
                  resultado.leitura_ok ? texto_do_motivo(resultado.decisao.motivo) : "falha",
                  (unsigned long)resultado.tempo_do_ciclo_ms);
}

// A tampa está parada embaixo do sensor: mede, decide, conta e põe na fila
static void ler_tampa_no_leitor()
{
    ResultadoDaTampa resultado;
    classificar_tampa_sob_sensor(resultado);
    resultado.tempo_do_ciclo_ms = millis() - momento_ir_entrada_viu_tampa_ms;

    contagem_por_destino[resultado.destino]++;
    soma_dos_tempos_de_ciclo_ms += resultado.tempo_do_ciclo_ms;
    ultima_tampa = resultado;
    tem_ultima_tampa = true;
    imprimir_linha_csv(resultado);

    // Anota onde o motor estava, para saber depois quanto a tampa andou
    posicao_motor_ultima_leitura = esteira_posicao_atual();
    if (quantidade_na_fila < MAXIMO_TAMPAS_NA_ESTEIRA)
    {
        fila_de_tampas[quantidade_na_fila].posicao_motor_na_leitura = posicao_motor_ultima_leitura;
        fila_de_tampas[quantidade_na_fila].destino = (uint8_t)resultado.destino;
        quantidade_na_fila++;
    }
    else
    {
        Serial.println("AVISO: fila cheia, esta tampa nao sera desviada.");
    }
}

// Abre o desviador de quem está chegando e tira da fila quem já caiu na caixa
static void atualizar_desviadores()
{
    const int32_t posicao_agora = esteira_posicao_atual();
    bool deve_abrir[QUANTIDADE_DESVIADORES] = {false};
    int tampas_que_continuam = 0;  // usado para "compactar" a fila
    for (int i = 0; i < quantidade_na_fila; i++)
    {
        const TampaNaEsteira tampa = fila_de_tampas[i];
        const float andou_mm = micropassos_para_milimetros(posicao_agora - tampa.posicao_motor_na_leitura);
        bool tampa_ainda_na_esteira;
        if (tampa.destino < QUANTIDADE_DESVIADORES)
        {
            // Janela do desviador: de (distância - ANTES) até (distância + DEPOIS)
            const float distancia_desviador = (float)ajustes.distancia_leitor_ate_desviador_mm[tampa.destino];
            const bool entrou_na_janela = andou_mm >= distancia_desviador - DESVIADOR_ABRE_ANTES_MM;
            const bool saiu_da_janela = andou_mm > distancia_desviador + DESVIADOR_FECHA_DEPOIS_MM;
            if (entrou_na_janela && !saiu_da_janela)
            {
                deve_abrir[tampa.destino] = true;
            }
            tampa_ainda_na_esteira = !saiu_da_janela;  // saiu da janela = já caiu na caixa
        }
        else
        {
            // Indefinida: não tem desviador, sai da fila quando chega no fim da esteira
            tampa_ainda_na_esteira = (andou_mm <= (float)ajustes.distancia_leitor_ate_fim_mm);
        }
        if (tampa_ainda_na_esteira)
        {
            fila_de_tampas[tampas_que_continuam++] = tampa;  // mantém na fila (sem buracos)
        }
    }
    quantidade_na_fila = tampas_que_continuam;

    // Só manda comando ao servo quando a posição precisa mudar (economiza o I2C)
    for (int destino = 0; destino < QUANTIDADE_DESVIADORES; destino++)
    {
        if (deve_abrir[destino] != desviador_esta_aberto[destino])
        {
            desviador_posicionar(destino, deve_abrir[destino]);
        }
    }
}

void separacao_iniciar()
{
    if (estado_separacao != SEPARACAO_PARADA || maquina_em_emergencia())
    {
        return;  // já está rodando ou em emergência
    }
    const int destino_repetido = destino_com_servo_repetido();
    if (destino_repetido >= 0)
    {
        Serial.printf("Separacao NAO iniciada: %s usa o mesmo servo de outro destino.\n",
                      NOME_DO_DESTINO[destino_repetido]);
        return;
    }
    // Guarda a velocidade dos testes e usa a velocidade da separação (mm/s -> micropassos/s)
    velocidade_dos_testes = esteira_velocidade_atual();
    esteira_definir_velocidade((uint32_t)milimetros_para_micropassos((float)ajustes.velocidade_esteira_mm_s));
    if (servos_estao_prontos())
    {
        for (int destino = 0; destino < QUANTIDADE_DESVIADORES; destino++)
        {
            desviador_posicionar(destino, false);  // todos os desviadores FECHADOS
        }
    }
    led_iluminacao_ligar(true);
    ir_entrada_via_tampa_antes = false;  // se já houver tampa na frente do IR de entrada, ela conta
    ir_saida_via_tampa_antes = sensor_ir_ve_tampa((uint8_t)ajustes.sensor_ir_saida);  // tampa parada lá não conta
    posicao_motor_ultima_contagem_saida = esteira_posicao_atual() - milimetros_para_micropassos(IR_SAIDA_IGNORA_REPETICAO_MM);
    // Truque: finge que a última leitura foi "longe", para o alimentador já começar ligado
    posicao_motor_ultima_leitura = esteira_posicao_atual() - milimetros_para_micropassos(ESPACO_MINIMO_ENTRE_TAMPAS_MM);
    imprimir_cabecalho_csv();
    esteira_girar_sem_parar();
    estado_separacao = SEPARACAO_ESPERANDO_TAMPA;
    momento_inicio_separacao_ms = millis();
}

void separacao_parar()
{
    if (estado_separacao == SEPARACAO_PARADA)
    {
        return;
    }
    tempo_acumulado_separando_ms += millis() - momento_inicio_separacao_ms;
    estado_separacao = SEPARACAO_PARADA;
    esteira_parar_com_rampa();
    alimentador_ligar(false);
    led_iluminacao_ligar(false);
    for (int destino = 0; destino < QUANTIDADE_DESVIADORES; destino++)
    {
        if (desviador_esta_aberto[destino])
        {
            desviador_posicionar(destino, false);
        }
    }
    esteira_definir_velocidade(velocidade_dos_testes);  // devolve a velocidade dos testes
    if (RELATORIO_ENVIAR_AO_PARAR && contagem_total() > 0)
    {
        relatorio_nuvem_enviar_sessao();  // só avisa a tarefa de envio (a parada não espera a internet)
    }
}

bool separacao_esta_rodando()
{
    return estado_separacao != SEPARACAO_PARADA;
}

const char* separacao_texto_do_estado()
{
    if (maquina_em_emergencia())
    {
        return "EMERGENCIA";
    }
    switch (estado_separacao)
    {
        case SEPARACAO_ESPERANDO_TAMPA:
            return "esperando tampa";
        case SEPARACAO_LEVANDO_AO_LEITOR:
            return "levando ao leitor";
        case SEPARACAO_ASSENTANDO:
            return "lendo";
        default:
            return "parada";
    }
}

int separacao_tampas_na_esteira()
{
    return quantidade_na_fila;
}

const ResultadoDaTampa& ultima_tampa_lida()
{
    return ultima_tampa;
}

bool existe_ultima_tampa()
{
    return tem_ultima_tampa;
}

// IR de saída (opcional): conta as tampas que chegaram ao fim da esteira.
// Só as "Indefinidas" deveriam chegar lá. Se chegar mais, algum desviador falhou.
static void verificar_ir_saida()
{
    const bool usa_ir_saida = ajustes.sensor_ir_saida != 0 && ajustes.sensor_ir_saida != ajustes.sensor_ir_entrada;
    if (!usa_ir_saida)
    {
        return;  // nenhum IR de saída escolhido (ou é o mesmo da entrada): não faz nada
    }
    const bool ve_tampa_agora = sensor_ir_ve_tampa((uint8_t)ajustes.sensor_ir_saida);
    // A esteira precisa ter andado um pouco desde a última contagem: assim, se o
    // sinal do IR "tremer" na borda da tampa, a mesma tampa não conta duas vezes.
    const float andou_desde_ultima_contagem_mm =
        micropassos_para_milimetros(esteira_posicao_atual() - posicao_motor_ultima_contagem_saida);
    if (ve_tampa_agora && !ir_saida_via_tampa_antes && andou_desde_ultima_contagem_mm >= IR_SAIDA_IGNORA_REPETICAO_MM)
    {
        contagem_fim_da_esteira++;
        posicao_motor_ultima_contagem_saida = esteira_posicao_atual();
        // Linha para a planilha: FIM;tempo;quantas chegaram;quantas deveriam chegar (Indefinidas)
        Serial.printf("FIM;%lu;%lu;%lu\n", (unsigned long)millis(), (unsigned long)contagem_fim_da_esteira,
                      (unsigned long)contagem_por_destino[DESTINO_INDEFINIDA]);
    }
    ir_saida_via_tampa_antes = ve_tampa_agora;
}

// Um "passo" da máquina de estados. É chamado em todo loop e nunca trava.
static void separacao_executar_passo()
{
    switch (estado_separacao)
    {
        case SEPARACAO_ESPERANDO_TAMPA:
        {
            // Alimentador: só solta tampa nova depois que a última andou o espaço mínimo.
            // Assim duas tampas nunca ficam juntas na janela de um desviador.
            const float andou_desde_ultima_mm =
                micropassos_para_milimetros(esteira_posicao_atual() - posicao_motor_ultima_leitura);
            alimentador_ligar(andou_desde_ultima_mm >= ESPACO_MINIMO_ENTRE_TAMPAS_MM);

            // Chegada de tampa = o IR de entrada passou de "vazio" para "tampa" (só na mudança)
            const bool ir_entrada_ve_tampa_agora = sensor_ir_ve_tampa((uint8_t)ajustes.sensor_ir_entrada);
            if (ir_entrada_ve_tampa_agora && !ir_entrada_via_tampa_antes)
            {
                momento_ir_entrada_viu_tampa_ms = millis();
                alimentador_ligar(false);  // segura as próximas tampas
                // Anda exatamente a distância do IR de entrada até o leitor e para lá
                const int32_t destino_motor =
                    esteira_posicao_atual() + milimetros_para_micropassos((float)ajustes.distancia_ir_entrada_ate_leitor_mm);
                esteira_ir_para_posicao(destino_motor);
                estado_separacao = SEPARACAO_LEVANDO_AO_LEITOR;
            }
            ir_entrada_via_tampa_antes = ir_entrada_ve_tampa_agora;
            break;
        }
        case SEPARACAO_LEVANDO_AO_LEITOR:
            if (!esteira_esta_andando())
            {
                momento_esteira_parou_ms = millis();  // chegou: começa a contar o tempo de assentar
                estado_separacao = SEPARACAO_ASSENTANDO;
            }
            break;
        case SEPARACAO_ASSENTANDO:
            if (millis() - momento_esteira_parou_ms >= TEMPO_TAMPA_ASSENTAR_MS)
            {
                ler_tampa_no_leitor();
                ir_entrada_via_tampa_antes = sensor_ir_ve_tampa((uint8_t)ajustes.sensor_ir_entrada);  // a mesma tampa não conta de novo
                esteira_girar_sem_parar();
                estado_separacao = SEPARACAO_ESPERANDO_TAMPA;
            }
            break;
        default:
            break;
    }
    atualizar_desviadores();  // em qualquer estado, cuida dos desviadores
    verificar_ir_saida();     // em qualquer estado, conta quem chegou ao fim
}

// =====================================================================
//  6) CONTAGEM E RELATÓRIO
// =====================================================================
uint32_t contagem_do_destino(int destino)
{
    if (destino < 0 || destino >= QUANTIDADE_DESTINOS)
    {
        return 0;
    }
    return contagem_por_destino[destino];
}

uint32_t contagem_total()
{
    uint32_t total = 0;
    for (int destino = 0; destino < QUANTIDADE_DESTINOS; destino++)
    {
        total += contagem_por_destino[destino];
    }
    return total;
}

uint32_t tempo_total_separando_ms()
{
    // Tempo das vezes anteriores + o tempo desta vez (se estiver rodando agora)
    const uint32_t tempo_desta_vez = separacao_esta_rodando() ? millis() - momento_inicio_separacao_ms : 0;
    return tempo_acumulado_separando_ms + tempo_desta_vez;
}

uint32_t contagem_chegaram_ao_fim()
{
    return contagem_fim_da_esteira;
}

uint32_t tempo_medio_do_ciclo_ms()
{
    const uint32_t total = contagem_total();
    return total ? soma_dos_tempos_de_ciclo_ms / total : 0;
}

void contagem_zerar()
{
    for (int destino = 0; destino < QUANTIDADE_DESTINOS; destino++)
    {
        contagem_por_destino[destino] = 0;
    }
    soma_dos_tempos_de_ciclo_ms = 0;
    tempo_acumulado_separando_ms = 0;
    momento_inicio_separacao_ms = millis();
    tem_ultima_tampa = false;
    contagem_fim_da_esteira = 0;
    relatorio_nuvem_contagem_foi_zerada();  // o relatório também recomeça do zero
}


void relatorio_imprimir_no_serial()
{
    const uint32_t total = contagem_total();
    Serial.println("\n=========== RELATORIO ===========");
    Serial.printf("E-mail do relatorio: %s\n", rede_email_escolhido()[0] ? rede_email_escolhido() : "(nenhum)");
    for (int destino = 0; destino < QUANTIDADE_DESTINOS; destino++)
    {
        const float porcentagem = total ? 100.0f * contagem_por_destino[destino] / total : 0.0f;
        Serial.printf("  %-10s %5lu  (%.1f %%)\n", NOME_DO_DESTINO[destino],
                      (unsigned long)contagem_por_destino[destino], porcentagem);
    }
    Serial.printf("  Total      %5lu   | ciclo medio %lu ms | tempo separando %lu s\n", (unsigned long)total,
                  (unsigned long)tempo_medio_do_ciclo_ms(), (unsigned long)(tempo_total_separando_ms() / 1000));
    if (ajustes.sensor_ir_saida != 0)
    {
        // Só as Indefinidas deveriam chegar ao fim; o que passar disso são desvios que falharam
        Serial.printf("  Chegaram ao fim (IR saida): %lu | deveriam chegar (Indefinidas): %lu\n",
                      (unsigned long)contagem_fim_da_esteira, (unsigned long)contagem_por_destino[DESTINO_INDEFINIDA]);
    }
    Serial.println("=================================");
}

// =====================================================================
//  7) EMERGÊNCIA, INÍCIO E LOOP
// =====================================================================
static bool emergencia_acionada = false;

bool maquina_em_emergencia()
{
    return emergencia_acionada;
}

// Para TUDO o que se move, sem rampa. Os servos ficam onde estão.
void maquina_parar_tudo()
{
    if (estado_separacao != SEPARACAO_PARADA)
    {
        tempo_acumulado_separando_ms += millis() - momento_inicio_separacao_ms;
    }
    estado_separacao = SEPARACAO_PARADA;
    esteira_parar_imediatamente();
    desligar_todas_saidas_pwm();
    alimentador_esta_ligado = false;
    led_iluminacao_ligar(false);
    esteira_definir_velocidade(velocidade_dos_testes);
}

void maquina_iniciar()
{
    ajustes_carregar_da_memoria();
    modelos_carregar_da_memoria();
    contagem_zerar();
    for (int destino = 0; destino < QUANTIDADE_DESVIADORES; destino++)
    {
        desviador_esta_aberto[destino] = false;
    }
}

void maquina_loop()
{
    // 1) Emergência: dispara na hora e vale para tudo
    const bool emergencia_agora = botao_emergencia_ativo();
    if (emergencia_agora && !emergencia_acionada)
    {
        emergencia_acionada = true;
        maquina_parar_tudo();
        quantidade_na_fila = 0;  // perdemos o rastreio das tampas: retire-as com a mão
        Serial.println("\n*** PARADA DE EMERGENCIA: esteira e motores desligados. ***");
    }
    else if (!emergencia_agora && emergencia_acionada)
    {
        emergencia_acionada = false;
        Serial.println("\n*** Emergencia liberada. ***");
    }

    // 2) Ciclo da separação (só se não estiver em emergência)
    if (!emergencia_acionada && estado_separacao != SEPARACAO_PARADA)
    {
        separacao_executar_passo();
    }
}
