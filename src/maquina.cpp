// =====================================================================
//  maquina.cpp - ajustes, medição, calibração, classificação,
//  ciclo da esteira, contagem e emergência
// =====================================================================
#include "projeto.h"
#include <Preferences.h>

using namespace cormath;

// =====================================================================
//  1) AJUSTES SALVOS NA MEMÓRIA (NVS, biblioteca Preferences)
// =====================================================================
Ajustes ajustes;

static Preferences memoria;
static const char* NVS_ESPACO = "tcc";     // "pasta" dos dados da máquina na NVS
static const uint32_t AJUSTES_VERSAO = 2;  // aumente se mudar a struct Ajustes (2 = servo por destino)

void ajustes_padrao()
{
    ajustes.limiar_t_x10 = COR_T_X10_PADRAO;
    ajustes.vel_mm_s = SEP_VEL_MM_S;
    ajustes.vib_pct = SEP_VIB_PCT;
    ajustes.ir_leitor_mm = SEP_IR1_LEITOR_MM;
    ajustes.fim_mm = SEP_FIM_MM;
    for (int k = 0; k < NUM_DESVIADORES; k++)
    {
        // Desviadores igualmente espaçados: o 1º (metal) a 120 mm, os outros a cada 60 mm
        ajustes.dist_mm[k] = SEP_DIST_1_MM + k * SEP_DIST_ENTRE_MM;
        ajustes.us_repouso[k] = SERVO_US_REPOUSO_PADRAO;
        ajustes.us_desvio[k] = SERVO_US_DESVIO_PADRAO;
        ajustes.servo_canal[k] = k;  // padrão: destino k no canal k (metal no 0, branca no 1...)
    }
}

// Dois destinos no mesmo servo brigariam pelo mesmo desviador (um abre, o outro fecha).
// Compara todos os pares; devolve o segundo destino do primeiro par repetido.
int servo_repetido()
{
    for (int a = 0; a < NUM_DESVIADORES; a++)
    {
        for (int b = a + 1; b < NUM_DESVIADORES; b++)
        {
            if (ajustes.servo_canal[a] == ajustes.servo_canal[b])
            {
                return b;
            }
        }
    }
    return -1;
}

bool ajustes_salvar()
{
    memoria.begin(NVS_ESPACO, false);  // false = leitura e escrita
    memoria.putUInt("aj_versao", AJUSTES_VERSAO);
    const size_t gravados = memoria.putBytes("ajustes", &ajustes, sizeof(ajustes));
    memoria.end();
    return gravados == sizeof(ajustes);
}

static void ajustes_carregar()
{
    ajustes_padrao();                 // se não houver nada salvo (ou for de outra versão), fica o padrão
    memoria.begin(NVS_ESPACO, true);  // true = só leitura
    if (memoria.getUInt("aj_versao", 0) == AJUSTES_VERSAO &&
        memoria.getBytesLength("ajustes") == sizeof(ajustes))
    {
        memoria.getBytes("ajustes", &ajustes, sizeof(ajustes));
    }
    memoria.end();
}

// =====================================================================
//  2) MEDIÇÃO DE UMA TAMPA
// =====================================================================
bool medir_tampa(Medida& m)
{
    if (!sensor_cor_pronto())
    {
        return false;
    }

    // Liga o LED (se estava apagado) e espera a luz estabilizar
    const bool led_antes = led_iluminacao_ligado();
    if (!led_antes)
    {
        led_iluminacao(true);
        delay(LED_ESPERA_MS);
    }

    // Faz LEITURAS_POR_TAMPA leituras seguidas (≈ 50 ms cada)
    LeituraCrua L[LEITURAS_POR_TAMPA];
    bool ok = true;
    for (int k = 0; k < LEITURAS_POR_TAMPA && ok; k++)
    {
        ok = sensor_cor_ler(L[k]);
    }
    if (!led_antes)
    {
        led_iluminacao(false);
    }
    if (!ok)
    {
        return false;
    }

    // Para cada canal, fica a MEDIANA das leituras (uma leitura ruim não estraga)
    // e normaliza: I = C / (ganho × t_int), que não depende do ganho escolhido.
    m.saturada = false;
    for (int i = 0; i < NUM_CANAIS; i++)
    {
        float v[LEITURAS_POR_TAMPA];
        for (int k = 0; k < LEITURAS_POR_TAMPA; k++)
        {
            v[k] = L[k].f[i];
        }
        const float c = mediana(v, LEITURAS_POR_TAMPA);
        m.f[i] = (uint16_t)c;
        m.I[i] = normalizar(c, sensor_cor_ganho_x(), sensor_cor_tint_ms());
    }
    for (int k = 0; k < LEITURAS_POR_TAMPA; k++)
    {
        m.saturada = m.saturada || L[k].saturada;
    }

    // z = (p1..p8, ln B): a "impressão digital" da cor
    ok = calcular_z(m.I, m.z);
    m.B = ok ? expf(m.z[NUM_CANAIS]) : 0.0f;
    return ok;
}

// =====================================================================
//  3) CALIBRAÇÃO DAS CORES
//  CAL_AMOSTRAS tampas por cor -> modelo: μ = mediana, σ = 1,4826 × MAD
// =====================================================================
static Modelo modelos[NUM_CORES];
static int cal_cor = -1;                     // cor sendo calibrada (-1 = nenhuma)
static int cal_n = 0;                        // amostras já medidas
static float cal_z[CAL_AMOSTRAS][NUM_COMP];  // as amostras

static void chave_da_cor(int cor, char* chave)
{
    snprintf(chave, 8, "cor%d", cor);  // "cor0", "cor1"...
}

static void modelos_carregar()
{
    char chave[8];
    memoria.begin(NVS_ESPACO, true);
    for (int c = 0; c < NUM_CORES; c++)
    {
        modelos[c].valido = false;
        chave_da_cor(c, chave);
        if (memoria.getBytesLength(chave) == sizeof(Modelo))
        {
            memoria.getBytes(chave, &modelos[c], sizeof(Modelo));
        }
    }
    memoria.end();
}

static bool modelo_salvar(int cor)
{
    char chave[8];
    chave_da_cor(cor, chave);
    memoria.begin(NVS_ESPACO, false);
    const size_t gravados = memoria.putBytes(chave, &modelos[cor], sizeof(Modelo));
    memoria.end();
    return gravados == sizeof(Modelo);
}

bool cor_calibrada(int cor)
{
    return cor >= 0 && cor < NUM_CORES && modelos[cor].valido;
}

const Modelo& modelo_da_cor(int cor)
{
    return modelos[cor];
}

void calibracao_comecar(int cor)
{
    cal_cor = cor;
    cal_n = 0;
}

int calibracao_amostras()
{
    return cal_n;
}

// Mede UMA amostra. Quando completar CAL_AMOSTRAS, calcula o modelo, salva e devolve true.
// 'msg' recebe um texto curto para a tela.
bool calibracao_medir(char* msg, int tam)
{
    if (cal_cor < 0 || cal_cor >= NUM_CORES)
    {
        snprintf(msg, tam, "Cor invalida");
        return false;
    }
    if (cal_n >= CAL_AMOSTRAS)
    {
        cal_n = 0;  // já tinha terminado: um clique novo recomeça
    }

    Medida m;
    if (!medir_tampa(m))
    {
        snprintf(msg, tam, "Falha na leitura");
        return false;
    }
    if (m.saturada)
    {
        snprintf(msg, tam, "Saturou: baixe ganho");
        return false;
    }
    memcpy(cal_z[cal_n], m.z, sizeof(m.z));
    cal_n++;
    if (cal_n < CAL_AMOSTRAS)
    {
        snprintf(msg, tam, "Ok! brilho B=%.0f", m.B);
        return false;
    }

    // Completou: μ = mediana e σ = 1,4826 × MAD de cada componente (com piso)
    Modelo novo;
    if (!modelo_calibrar(cal_z, cal_n, COR_PISO_PROP, COR_PISO_LNB, novo))
    {
        snprintf(msg, tam, "Erro no calculo");
        return false;
    }
    modelos[cal_cor] = novo;
    snprintf(msg, tam, modelo_salvar(cal_cor) ? "SALVA na memoria!" : "Erro ao salvar");
    return true;
}

void calibracao_apagar(int cor)
{
    if (cor < 0 || cor >= NUM_CORES)
    {
        return;
    }
    char chave[8];
    chave_da_cor(cor, chave);
    modelos[cor].valido = false;
    memoria.begin(NVS_ESPACO, false);
    memoria.remove(chave);
    memoria.end();
}

// =====================================================================
//  4) CLASSIFICAÇÃO
//  Metal tem prioridade. Senão, aceita a cor mais próxima se D <= T e se a
//  segunda estiver pelo menos COR_MARGEM vezes mais longe.
// =====================================================================
bool classificar_tampa(Resultado& r)
{
    memset(&r, 0, sizeof(r));  // começa tudo zerado (se a leitura falhar, o CSV sai com zeros)
    r.metal = metal_confirmado();
    r.leitura_ok = medir_tampa(r.medida);
    if (r.leitura_ok)
    {
        const float T = ajustes.limiar_t_x10 / 10.0f;
        r.decisao = decidir(modelos, NUM_CORES, r.medida.z, T, COR_MARGEM, r.dist);
    }
    else
    {
        r.decisao.cor = -1;
        r.decisao.melhor = -1;
        r.decisao.d_min = 1e30f;
        r.decisao.d_segunda = 1e30f;
        r.decisao.motivo = DEC_SEM_MODELO;
        for (int c = 0; c < NUM_CORES; c++)
        {
            r.dist[c] = -1.0f;
        }
    }

    if (r.metal)
    {
        r.destino = DEST_METAL;
    }
    else if (r.decisao.cor >= 0)
    {
        r.destino = DESTINO_DA_COR(r.decisao.cor);
    }
    else
    {
        r.destino = DEST_INDEFINIDA;
    }
    return r.leitura_ok;
}

const char* motivo_texto(int motivo)
{
    switch (motivo)
    {
        case DEC_OK:
            return "aceita";
        case DEC_SEM_MODELO:
            return "sem calibracao";
        case DEC_LONGE:
            return "longe (D>T)";
        case DEC_AMBIGUA:
            return "ambigua";
        default:
            return "?";
    }
}

// =====================================================================
//  5) CICLO DE SEPARAÇÃO
//  ANDANDO -> (IR1 vê a tampa) -> INDO_AO_LEITOR -> (parou) -> ASSENTANDO
//  -> (mede e decide) -> ANDANDO
//  A fila guarda a posição do motor na leitura e o destino de cada tampa:
//  andou_mm = (pos_agora - pos_leitura) × mm_por_micropasso
// =====================================================================
enum EstadoSeparacao
{
    SEP_PARADA,
    SEP_ANDANDO,
    SEP_INDO_AO_LEITOR,
    SEP_ASSENTANDO
};

struct TampaNaEsteira
{
    int32_t pos_leitura;  // posição do motor (micropassos) quando a tampa foi lida
    uint8_t destino;
};

static int estado = SEP_PARADA;
static TampaNaEsteira fila[SEP_FILA_MAX];
static int fila_n = 0;
static bool desviador_aberto[NUM_DESVIADORES];
static bool alimentador_ligado = false;
static int32_t pos_ultima_leitura = 0;
static bool ir1_antes = false;
static uint32_t t_ir1 = 0;
static uint32_t t_parou = 0;
static uint32_t vel_testes_hz = STEPPER_VEL_HZ;  // velocidade dos testes, restaurada ao parar

static Resultado ultima;
static bool tem_ultima = false;

// Contagem por destino (relatório)
static uint32_t cont[NUM_DESTINOS];
static uint32_t soma_ciclos_ms = 0;
static uint32_t tempo_rodando_ms = 0;  // soma das vezes em que a separação rodou
static uint32_t inicio_rodando_ms = 0;

static void alimentador(bool ligar)
{
    if (ligar == alimentador_ligado)
    {
        return;
    }
    alimentador_ligado = ligar;
    const uint8_t pct = ligar ? (uint8_t)ajustes.vib_pct : 0;
    vibracao_definir(1, pct);
    vibracao_definir(2, pct);
}

static void desviador(int k, bool abrir)
{
    desviador_aberto[k] = abrir;
    const uint8_t canal = (uint8_t)ajustes.servo_canal[k];  // o servo escolhido para este destino
    servo_escrever_us(canal, (uint16_t)(abrir ? ajustes.us_desvio[k] : ajustes.us_repouso[k]));
}

static void csv_cabecalho()
{
    Serial.print("CSV;t_ms;metal");
    for (int i = 1; i <= 8; i++)
    {
        Serial.printf(";F%d", i);
    }
    Serial.print(";B");
    for (int c = 0; c < NUM_CORES; c++)
    {
        Serial.printf(";D_%s", NOMES_DESTINO[DESTINO_DA_COR(c)]);
    }
    Serial.println(";destino;motivo;ciclo_ms");
}

static void csv_linha(const Resultado& r)
{
    Serial.printf("CSV;%lu;%d", (unsigned long)millis(), r.metal ? 1 : 0);
    for (int i = 0; i < 8; i++)
    {
        Serial.printf(";%u", r.medida.f[i]);
    }
    Serial.printf(";%.2f", r.medida.B);
    for (int c = 0; c < NUM_CORES; c++)
    {
        Serial.printf(";%.2f", r.dist[c]);
    }
    Serial.printf(";%s;%s;%lu\n", NOMES_DESTINO[r.destino],
                  r.leitura_ok ? motivo_texto(r.decisao.motivo) : "falha", (unsigned long)r.ciclo_ms);
}

// A tampa está parada sob o sensor: mede, decide, conta e põe na fila
static void ler_tampa_no_leitor()
{
    Resultado r;
    classificar_tampa(r);
    r.ciclo_ms = millis() - t_ir1;

    cont[r.destino]++;
    soma_ciclos_ms += r.ciclo_ms;
    ultima = r;
    tem_ultima = true;
    csv_linha(r);

    pos_ultima_leitura = esteira_posicao();
    if (fila_n < SEP_FILA_MAX)
    {
        fila[fila_n].pos_leitura = pos_ultima_leitura;
        fila[fila_n].destino = (uint8_t)r.destino;
        fila_n++;
    }
    else
    {
        Serial.println("AVISO: fila cheia, esta tampa nao sera desviada.");
    }
}

// Abre o desviador de quem está chegando e tira da fila quem já caiu na caixa
static void atualizar_desviadores()
{
    const int32_t pos = esteira_posicao();
    bool abrir[NUM_DESVIADORES] = {false};
    int j = 0;
    for (int i = 0; i < fila_n; i++)
    {
        const TampaNaEsteira t = fila[i];
        const float andou_mm = micropassos_para_mm(pos - t.pos_leitura);
        bool continua = true;
        if (t.destino < NUM_DESVIADORES)
        {
            // Janela do desviador: de (d - ANTES) até (d + DEPOIS) milímetros depois do leitor
            const float d = (float)ajustes.dist_mm[t.destino];
            if (andou_mm >= d - SEP_ANTES_MM && andou_mm <= d + SEP_DEPOIS_MM)
            {
                abrir[t.destino] = true;
            }
            continua = (andou_mm <= d + SEP_DEPOIS_MM);
        }
        else
        {
            continua = (andou_mm <= (float)ajustes.fim_mm);  // indefinida: cai no fim
        }
        if (continua)
        {
            fila[j++] = t;  // compacta a fila sem as tampas que já saíram
        }
    }
    fila_n = j;

    // Só manda comando ao servo quando o estado muda
    for (int k = 0; k < NUM_DESVIADORES; k++)
    {
        if (abrir[k] != desviador_aberto[k])
        {
            desviador(k, abrir[k]);
        }
    }
}

void separacao_iniciar()
{
    if (estado != SEP_PARADA || maquina_em_emergencia())
    {
        return;
    }
    const int repetido = servo_repetido();
    if (repetido >= 0)
    {
        Serial.printf("Separacao NAO iniciada: %s usa o mesmo servo de outro destino.\n",
                      NOMES_DESTINO[repetido]);
        return;
    }
    vel_testes_hz = esteira_velocidade();
    esteira_definir_velocidade((uint32_t)mm_para_micropassos((float)ajustes.vel_mm_s));
    if (servos_prontos())
    {
        for (int k = 0; k < NUM_DESVIADORES; k++)
        {
            desviador(k, false);  // todos os desviadores abertos (fora da esteira)
        }
    }
    led_iluminacao(true);
    ir1_antes = false;  // se já houver tampa na frente do IR1, ela conta
    // Faz o alimentador começar ligado (como se a última leitura tivesse sido longe)
    pos_ultima_leitura = esteira_posicao() - mm_para_micropassos(SEP_ESPACO_MM);
    csv_cabecalho();
    esteira_girar();
    estado = SEP_ANDANDO;
    inicio_rodando_ms = millis();
}

void separacao_parar()
{
    if (estado == SEP_PARADA)
    {
        return;
    }
    tempo_rodando_ms += millis() - inicio_rodando_ms;
    estado = SEP_PARADA;
    esteira_parar_suave();
    alimentador(false);
    led_iluminacao(false);
    for (int k = 0; k < NUM_DESVIADORES; k++)
    {
        if (desviador_aberto[k])
        {
            desviador(k, false);
        }
    }
    esteira_definir_velocidade(vel_testes_hz);  // a velocidade dos testes volta
    if (RELATORIO_AUTO_AO_PARAR && contagem_total() > 0)
    {
        email_enviar_relatorio();  // só avisa a tarefa do núcleo 0 (não trava a parada)
    }
}

bool separacao_rodando()
{
    return estado != SEP_PARADA;
}

const char* separacao_estado_texto()
{
    if (maquina_em_emergencia())
    {
        return "EMERGENCIA";
    }
    switch (estado)
    {
        case SEP_ANDANDO:
            return "esperando tampa";
        case SEP_INDO_AO_LEITOR:
            return "levando ao leitor";
        case SEP_ASSENTANDO:
            return "lendo";
        default:
            return "parada";
    }
}

int separacao_tampas_na_esteira()
{
    return fila_n;
}

const Resultado& ultima_tampa()
{
    return ultima;
}

bool existe_ultima_tampa()
{
    return tem_ultima;
}

// Uma volta da máquina de estados (chamada em todo loop)
static void separacao_passo()
{
    switch (estado)
    {
        case SEP_ANDANDO:
        {
            // Alimentador: só solta tampa nova depois que a última andou SEP_ESPACO_MM.
            // Assim duas tampas nunca ficam na mesma janela de um desviador.
            const float desde_ultima = micropassos_para_mm(esteira_posicao() - pos_ultima_leitura);
            alimentador(desde_ultima >= SEP_ESPACO_MM);

            // Chegada de tampa = IR1 passou de "vazio" para "tampa" (borda)
            const bool ir1 = ir_presente(1);
            if (ir1 && !ir1_antes)
            {
                t_ir1 = millis();
                alimentador(false);
                esteira_mover_ate(esteira_posicao() + mm_para_micropassos((float)ajustes.ir_leitor_mm));
                estado = SEP_INDO_AO_LEITOR;
            }
            ir1_antes = ir1;
            break;
        }
        case SEP_INDO_AO_LEITOR:
            if (!esteira_em_movimento())
            {
                t_parou = millis();
                estado = SEP_ASSENTANDO;
            }
            break;
        case SEP_ASSENTANDO:
            if (millis() - t_parou >= SEP_ASSENTAR_MS)
            {
                ler_tampa_no_leitor();
                ir1_antes = ir_presente(1);  // a mesma tampa ainda na frente do IR1 não conta de novo
                esteira_girar();
                estado = SEP_ANDANDO;
            }
            break;
        default:
            break;
    }
    atualizar_desviadores();
}

// =====================================================================
//  6) CONTAGEM E RELATÓRIO
// =====================================================================
uint32_t contagem(int destino)
{
    return (destino >= 0 && destino < NUM_DESTINOS) ? cont[destino] : 0;
}

uint32_t contagem_total()
{
    uint32_t total = 0;
    for (int k = 0; k < NUM_DESTINOS; k++)
    {
        total += cont[k];
    }
    return total;
}

uint32_t separacao_tempo_ms()
{
    return tempo_rodando_ms + (estado != SEP_PARADA ? millis() - inicio_rodando_ms : 0);
}

uint32_t ciclo_medio_ms()
{
    const uint32_t total = contagem_total();
    return total ? soma_ciclos_ms / total : 0;
}

void contagem_zerar()
{
    for (int k = 0; k < NUM_DESTINOS; k++)
    {
        cont[k] = 0;
    }
    soma_ciclos_ms = 0;
    tempo_rodando_ms = 0;
    inicio_rodando_ms = millis();
    tem_ultima = false;
    email_contagem_zerada();
}

void relatorio_imprimir()
{
    const uint32_t total = contagem_total();
    Serial.println("\n=========== RELATORIO ===========");
    Serial.printf("E-mail do relatorio: %s\n",
                  rede_email_atual()[0] ? rede_email_atual() : "(nenhum escolhido)");
    for (int k = 0; k < NUM_DESTINOS; k++)
    {
        const float pct = total ? 100.0f * cont[k] / total : 0.0f;
        Serial.printf("  %-10s %5lu  (%.1f %%)\n", NOMES_DESTINO[k], (unsigned long)cont[k], pct);
    }
    Serial.printf("  Total      %5lu   | ciclo medio %lu ms\n", (unsigned long)total,
                  (unsigned long)ciclo_medio_ms());
    Serial.println("=================================");
}

// =====================================================================
//  7) EMERGÊNCIA, INÍCIO E LOOP
// =====================================================================
static bool em_emergencia = false;

bool maquina_em_emergencia()
{
    return em_emergencia;
}

// Para TUDO o que se move, sem rampa. Os servos ficam onde estão (mover servo
// também é movimento).
void maquina_parar_tudo()
{
    if (estado != SEP_PARADA)
    {
        tempo_rodando_ms += millis() - inicio_rodando_ms;
    }
    estado = SEP_PARADA;
    esteira_parar_emergencia();
    pwm_parar_todos();
    alimentador_ligado = false;
    led_iluminacao(false);
    esteira_definir_velocidade(vel_testes_hz);
}

void maquina_iniciar()
{
    ajustes_carregar();
    modelos_carregar();
    contagem_zerar();
    for (int k = 0; k < NUM_DESVIADORES; k++)
    {
        desviador_aberto[k] = false;
    }
}

void maquina_loop()
{
    // 1) Emergência: dispara na hora e vale para tudo
    const bool emergencia = emergencia_estavel();
    if (emergencia && !em_emergencia)
    {
        em_emergencia = true;
        maquina_parar_tudo();
        fila_n = 0;  // as tampas na esteira perdem o rastreio: retire-as com a mão
        Serial.println("\n*** PARADA DE EMERGENCIA: esteira e motores desligados. ***");
    }
    else if (!emergencia && em_emergencia)
    {
        em_emergencia = false;
        Serial.println("\n*** Emergencia liberada. ***");
    }

    // 2) Ciclo de separação
    if (!em_emergencia && estado != SEP_PARADA)
    {
        separacao_passo();
    }
}
