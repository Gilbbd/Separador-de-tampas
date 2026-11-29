// =====================================================================
//  interface.cpp - encoder KY-040, display OLED e árvore do menu
//  Itens: item_acao, item_valor, item_vivo e item_tela (árvore no fim).
// =====================================================================
#include "projeto.h"
#include "ui_logica.h"
#include <Wire.h>
#include "driver/gpio.h"

#if USAR_OLED
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#endif

using namespace ui;

typedef char Linhas[][MENU_TEXTO_MAX];  // atalho para "as linhas de uma tela"

static Menu menu;

// =====================================================================
//  1) ENCODER KY-040 (giro por interrupção, botão lido no loop)
// =====================================================================
static Quadratura quad;               // decodificador do giro (lib/ui_logica)
static Botao botao;                   // debounce e clique longo (lib/ui_logica)
static volatile int16_t cliques = 0;  // cliques de giro ainda não entregues (+ direita, - esquerda)
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

static inline uint8_t ler_estado_quadratura()
{
    return (uint8_t)((gpio_get_level((gpio_num_t)PIN_ENC_CLK) << 1) | gpio_get_level((gpio_num_t)PIN_ENC_DT));
}

// Interrupção: roda a cada mudança de CLK ou DT. Curta de propósito.
static void IRAM_ATTR isr_encoder()
{
    const int8_t c = quad_atualizar(quad, ler_estado_quadratura());
    if (c != 0)
    {
        portENTER_CRITICAL_ISR(&mux);
        int16_t novo = cliques + c;
        if (novo > 30)
        {
            novo = 30;  // limite: giro muito rápido com o loop travado
        }
        if (novo < -30)
        {
            novo = -30;
        }
        cliques = novo;
        portEXIT_CRITICAL_ISR(&mux);
    }
}

static void encoder_iniciar()
{
    quad_iniciar(quad, ler_estado_quadratura(), ENC_TRANSICOES_POR_CLIQUE, ENC_INVERTER != 0);
    botao_iniciar(botao, BTN_DEBOUNCE_MS, BTN_LONGO_MS);
    cliques = 0;
    attachInterrupt(digitalPinToInterrupt(PIN_ENC_CLK), isr_encoder, CHANGE);
    attachInterrupt(digitalPinToInterrupt(PIN_ENC_DT), isr_encoder, CHANGE);
}

// Devolve o próximo evento (EV_ESQ, EV_DIR, EV_CLIQUE, EV_LONGO) ou EV_NADA
static int encoder_proximo_evento()
{
    // 1) Giro: entrega um clique por chamada
    int16_t c;
    portENTER_CRITICAL(&mux);
    c = cliques;
    if (c > 0)
    {
        cliques = c - 1;
    }
    else if (c < 0)
    {
        cliques = c + 1;
    }
    portEXIT_CRITICAL(&mux);
    if (c > 0)
    {
        return EV_DIR;
    }
    if (c < 0)
    {
        return EV_ESQ;
    }

    // 2) Botão
    const int b = botao_atualizar(botao, encoder_sw_apertado(), millis());
    if (b == BTN_CLIQUE)
    {
        return EV_CLIQUE;
    }
    if (b == BTN_LONGO)
    {
        return EV_LONGO;
    }
    return EV_NADA;
}

// =====================================================================
//  2) TELAS
// =====================================================================

// Menu no Serial Monitor (usado se o OLED não responder)
class TelaSerial : public Tela
{
public:
    void desenhar_item(const char* titulo, int pos, int total, const char* nome, const char* valor,
                       bool editando, const char* rodape) override
    {
        Serial.printf("\n[%s %d/%d]  %s%s%s%s   (%s)\n", titulo, pos, total, nome, valor ? " = " : "",
                      valor ? valor : "", editando ? " <- gire" : "", rodape);
    }
    void desenhar_linhas(const char* titulo, const char* const* linhas, int n, const char* rodape) override
    {
        Serial.printf("\n==== %s ====\n", titulo);
        for (int i = 0; i < n; i++)
        {
            Serial.printf("  %s\n", linhas[i]);
        }
        Serial.printf("---- %s\n", rodape);
    }
};
static TelaSerial tela_serial;

#if USAR_OLED
// OLED de duas cores: y 0-15 amarelo (título e dica), y 16-63 azul (item em
// letra grande). Fonte 1 = 6x8 px, fonte 2 = 12x16 px. I2C a 400 kHz só no desenho.
static Adafruit_SSD1306 oled(OLED_LARGURA, OLED_ALTURA, &Wire, -1, 400000UL, (uint32_t)I2C_CLOCK_HZ);

static const int OLED_Y_AZUL = 16;       // primeira linha de pixel azul
static const int OLED_ALTURA_AZUL = 48;  // 64 - 16
static const int LETRAS_GRANDES = 10;    // 120 px / 12 px por letra

// Escreve um texto centralizado na horizontal. 'negativo' = texto escuro numa caixa clara.
static void texto_centralizado(const char* t, int y, int tamanho, bool negativo)
{
    const int largura = (int)strlen(t) * 6 * tamanho;
    int x = (OLED_LARGURA - largura) / 2;
    if (x < 0)
    {
        x = 0;
    }
    oled.setTextSize(tamanho);
    if (negativo)
    {
        oled.fillRect(x - 3, y - 1, largura + 4, 8 * tamanho, SSD1306_WHITE);
        oled.setTextColor(SSD1306_BLACK);
    }
    else
    {
        oled.setTextColor(SSD1306_WHITE);
    }
    oled.setCursor(x, y);
    oled.print(t);
    oled.setTextColor(SSD1306_WHITE);
}

// Faixa amarela: título em cima (e "pos/total" à direita, se houver) e a dica embaixo
static void desenhar_faixa_amarela(const char* titulo, int pos, int total, const char* rodape)
{
    char numero[24] = "";
    if (total > 0)
    {
        snprintf(numero, sizeof(numero), "%d/%d", pos, total);
    }
    const int cabe = 21 - (int)strlen(numero) - 1;  // letras do título que sobram
    oled.setTextSize(1);
    oled.setTextColor(SSD1306_WHITE);
    oled.setCursor(0, 0);
    oled.printf("%.*s", cabe, titulo);
    if (numero[0] != '\0')
    {
        oled.setCursor(OLED_LARGURA - 6 * (int)strlen(numero), 0);
        oled.print(numero);
    }
    texto_centralizado(rodape, 8, 1, false);
}

class TelaOled : public Tela
{
public:
    // Carrossel: um item por vez, em letra grande
    void desenhar_item(const char* titulo, int pos, int total, const char* nome, const char* valor,
                       bool editando, const char* rodape) override
    {
        oled.clearDisplay();
        oled.setTextWrap(false);
        desenhar_faixa_amarela(titulo, pos, total, rodape);

        // Até 3 linhas grandes: o nome (quebrado por palavras) e, se houver, o valor na última
        char l[3][MENU_TEXTO_MAX];
        int n = quebrar_texto(nome, LETRAS_GRANDES, l, valor ? 2 : 3);
        if (valor != nullptr)
        {
            snprintf(l[n], MENU_TEXTO_MAX, "%s", valor);
            n++;
        }
        // Centraliza o bloco de linhas na faixa azul
        const int y0 = OLED_Y_AZUL + (OLED_ALTURA_AZUL - 16 * n) / 2;
        for (int i = 0; i < n; i++)
        {
            const bool e_o_valor = (valor != nullptr && i == n - 1);
            texto_centralizado(l[i], y0 + 16 * i, 2, e_o_valor && editando);  // editando: valor em negativo
        }

        // Setas nos lados: girando, aparece o item vizinho
        if (total > 1 && !editando)
        {
            oled.fillTriangle(0, 40, 3, 36, 3, 44, SSD1306_WHITE);
            oled.fillTriangle(127, 40, 124, 36, 124, 44, SSD1306_WHITE);
        }
        oled.display();
#if UI_ESPELHO_SERIAL
        tela_serial.desenhar_item(titulo, pos, total, nome, valor, editando, rodape);
#endif
    }

    // Tela viva: até 5 linhas pequenas na faixa azul (y = 17, 26, 35, 44, 53).
    // Se forem poucas e curtas (até 3 linhas de até 10 letras), usa letra grande.
    void desenhar_linhas(const char* titulo, const char* const* linhas, int n, const char* rodape) override
    {
        oled.clearDisplay();
        oled.setTextWrap(false);
        desenhar_faixa_amarela(titulo, 0, 0, rodape);
        bool grande = (n > 0 && n <= 3);
        for (int i = 0; i < n; i++)
        {
            if ((int)strlen(linhas[i]) > LETRAS_GRANDES)
            {
                grande = false;
            }
        }
        if (grande)
        {
            const int y0 = OLED_Y_AZUL + (OLED_ALTURA_AZUL - 16 * n) / 2;
            for (int i = 0; i < n; i++)
            {
                texto_centralizado(linhas[i], y0 + 16 * i, 2, false);
            }
        }
        else
        {
            oled.setTextSize(1);
            for (int i = 0; i < n; i++)
            {
                oled.setCursor(0, OLED_Y_AZUL + 1 + 9 * i);
                oled.print(linhas[i]);
            }
        }
        oled.display();
#if UI_ESPELHO_SERIAL
        tela_serial.desenhar_linhas(titulo, linhas, n, rodape);
#endif
    }
};
static TelaOled tela_oled;
#endif

// =====================================================================
//  3) FUNÇÕES DO MENU
// =====================================================================

// Testes manuais não podem brigar com a separação nem com a emergência
static bool livre_para_testar()
{
    if (maquina_em_emergencia())
    {
        menu.aviso("Emergencia ativa!");
        return false;
    }
    if (separacao_rodando())
    {
        menu.aviso("Pare a separacao");
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------
//  3.1) SEPARAR
// ---------------------------------------------------------------------
static int cores_calibradas()
{
    int n = 0;
    for (int c = 0; c < NUM_CORES; c++)
    {
        n += cor_calibrada(c) ? 1 : 0;
    }
    return n;
}

static void acao_iniciar()
{
    if (maquina_em_emergencia())
    {
        menu.aviso("Emergencia ativa!");
        return;
    }
    const int repetido = servo_repetido();
    if (repetido >= 0)
    {
        char texto[MENU_TEXTO_MAX];
        snprintf(texto, sizeof(texto), "Servo igual: %s", NOMES_DESTINO[repetido]);
        menu.aviso(texto, 4000);
        return;
    }
    separacao_iniciar();
    menu.aviso(cores_calibradas() ? "Separando..." : "Separando SEM cores");
}

static void acao_parar()
{
    separacao_parar();
    menu.aviso("Parando...");
}

static int tela_painel(int, Linhas l, int)
{
    snprintf(l[0], MENU_TEXTO_MAX, "%s", separacao_estado_texto());
    snprintf(l[1], MENU_TEXTO_MAX, "Na esteira: %d", separacao_tampas_na_esteira());
    snprintf(l[2], MENU_TEXTO_MAX, "Ultima: %s",
             existe_ultima_tampa() ? NOMES_DESTINO[ultima_tampa().destino] : "-");
    snprintf(l[3], MENU_TEXTO_MAX, "Total: %lu", (unsigned long)contagem_total());
    snprintf(l[4], MENU_TEXTO_MAX, "%ldmm/s vib %ld%%", (long)ajustes.vel_mm_s, (long)ajustes.vib_pct);
    return 5;
}

// ---------------------------------------------------------------------
//  3.2) RESULTADOS
// ---------------------------------------------------------------------
static_assert(NUM_DESTINOS == 8, "A tela de contagem mostra 8 destinos: ajuste tela_contagem()");

static int tela_contagem(int, Linhas l, int)
{
    // Duas colunas por linha: "Nome(5 letras) contagem | Nome contagem"
    snprintf(l[0], MENU_TEXTO_MAX, "Total %lu ciclo %lums", (unsigned long)contagem_total(),
             (unsigned long)ciclo_medio_ms());
    const int ordem[8] = {DEST_METAL, DEST_INDEFINIDA, 1, 2, 3, 4, 5, 6};
    for (int i = 0; i < 4; i++)
    {
        const int a = ordem[2 * i];
        const int b = ordem[2 * i + 1];
        snprintf(l[1 + i], MENU_TEXTO_MAX, "%-5.5s%3lu | %-5.5s%3lu", NOMES_DESTINO[a],
                 (unsigned long)contagem(a), NOMES_DESTINO[b], (unsigned long)contagem(b));
    }
    return 5;
}

// Mostra um Resultado em 5 linhas (usado pela "Ultima tampa" e pelo "Testar leitura")
static int mostrar_resultado(const Resultado& r, Linhas l)
{
    if (!r.leitura_ok)
    {
        snprintf(l[0], MENU_TEXTO_MAX, "Falha na leitura");
        snprintf(l[1], MENU_TEXTO_MAX, "do AS7341");
        snprintf(l[2], MENU_TEXTO_MAX, "Metal: %s", r.metal ? "SIM" : "nao");
        return 3;
    }
    snprintf(l[0], MENU_TEXTO_MAX, "-> %s", NOMES_DESTINO[r.destino]);
    if (r.decisao.melhor >= 0)
    {
        snprintf(l[1], MENU_TEXTO_MAX, "Perto: %s", NOMES_DESTINO[DESTINO_DA_COR(r.decisao.melhor)]);
        if (r.decisao.d_segunda < 1e29f)
        {
            snprintf(l[2], MENU_TEXTO_MAX, "D=%.1f 2a=%.1f", r.decisao.d_min, r.decisao.d_segunda);
        }
        else
        {
            snprintf(l[2], MENU_TEXTO_MAX, "D=%.1f T=%.1f", r.decisao.d_min, ajustes.limiar_t_x10 / 10.0f);
        }
    }
    else
    {
        snprintf(l[1], MENU_TEXTO_MAX, "Nenhuma cor");
        snprintf(l[2], MENU_TEXTO_MAX, "calibrada");
    }
    snprintf(l[3], MENU_TEXTO_MAX, "Metal:%s B=%.0f%s", r.metal ? "SIM" : "nao", r.medida.B,
             r.medida.saturada ? " SAT" : "");
    snprintf(l[4], MENU_TEXTO_MAX, "%s", motivo_texto(r.decisao.motivo));
    return 5;
}

static int tela_ultima(int, Linhas l, int)
{
    if (!existe_ultima_tampa())
    {
        snprintf(l[0], MENU_TEXTO_MAX, "Nenhuma tampa ainda");
        return 1;
    }
    return mostrar_resultado(ultima_tampa(), l);
}

static void acao_zerar()
{
    contagem_zerar();
    menu.aviso("Contagem zerada");
}

static void acao_relatorio_serial()
{
    relatorio_imprimir();
    menu.aviso("Enviado ao Serial");
}

// ---------------------------------------------------------------------
//  3.3) CALIBRAR CORES
// ---------------------------------------------------------------------
static char cal_msg[MENU_TEXTO_MAX];

// Tela de calibração de UMA cor: cada clique mede uma tampa.
static int tela_calibrar_cor(int cor, int ev, Linhas l)
{
    if (ev == EV_ENTRAR)
    {
        separacao_parar();  // calibra com a esteira parada
        calibracao_comecar(cor);
        led_iluminacao(true);
        snprintf(cal_msg, sizeof(cal_msg), "Ponha a tampa");
    }
    else if (ev == EV_CLIQUE)
    {
        calibracao_medir(cal_msg, sizeof(cal_msg));
    }
    else if (ev == EV_SAIR)
    {
        led_iluminacao(false);
    }
    const char* nome = NOMES_DESTINO[DESTINO_DA_COR(cor)];
    snprintf(l[0], MENU_TEXTO_MAX, "%s: %s", nome, cor_calibrada(cor) ? "calibrada" : "sem calib.");
    snprintf(l[1], MENU_TEXTO_MAX, "Amostra %d de %d", calibracao_amostras(), CAL_AMOSTRAS);
    snprintf(l[2], MENU_TEXTO_MAX, "%s", cal_msg);
    snprintf(l[3], MENU_TEXTO_MAX, "Troque/gire a tampa");
    snprintf(l[4], MENU_TEXTO_MAX, "e clique para medir");
    return 5;
}

// Uma função por cor (o menu precisa de um ponteiro de função sem parâmetro extra).
// template<int C> gera automaticamente tela_cal<0>, tela_cal<1>, ...
template <int C> static int tela_cal(int ev, Linhas l, int)
{
    return tela_calibrar_cor(C, ev, l);
}

// Testar leitura: mede a tampa sob o sensor e mostra a decisão (não mexe na esteira)
static Resultado teste_r;
static bool teste_tem = false;

static int tela_testar(int ev, Linhas l, int)
{
    if (ev == EV_ENTRAR)
    {
        separacao_parar();
        teste_tem = false;
    }
    else if (ev == EV_CLIQUE)
    {
        classificar_tampa(teste_r);
        teste_tem = true;
    }
    if (!teste_tem)
    {
        snprintf(l[0], MENU_TEXTO_MAX, "Ponha uma tampa sob");
        snprintf(l[1], MENU_TEXTO_MAX, "o sensor e clique.");
        snprintf(l[2], MENU_TEXTO_MAX, "Cores calibradas: %d", cores_calibradas());
        return 3;
    }
    return mostrar_resultado(teste_r, l);
}

static int tela_situacao(int, Linhas l, int)
{
    // Duas cores por linha: "Branca  ok Azul    --"
    for (int i = 0; i < 3; i++)
    {
        const int a = 2 * i;
        const int b = 2 * i + 1;
        snprintf(l[i], MENU_TEXTO_MAX, "%-8.8s%2s %-8.8s%2s", NOMES_DESTINO[DESTINO_DA_COR(a)],
                 cor_calibrada(a) ? "ok" : "--", NOMES_DESTINO[DESTINO_DA_COR(b)],
                 cor_calibrada(b) ? "ok" : "--");
    }
    snprintf(l[3], MENU_TEXTO_MAX, "Calibradas: %d de %d", cores_calibradas(), NUM_CORES);
    snprintf(l[4], MENU_TEXTO_MAX, "Limiar T = %.1f", ajustes.limiar_t_x10 / 10.0f);
    return 5;
}

// Apagar a calibração de uma cor: gire escolhe, clique duas vezes apaga
static int apagar_sel = 0;
static bool apagar_confirmar = false;

static int tela_apagar(int ev, Linhas l, int)
{
    if (ev == EV_ENTRAR)
    {
        apagar_sel = 0;
        apagar_confirmar = false;
        snprintf(cal_msg, sizeof(cal_msg), "clique 2x: apaga");
    }
    else if (ev == EV_DIR || ev == EV_ESQ)
    {
        apagar_sel = (apagar_sel + (ev == EV_DIR ? 1 : NUM_CORES - 1)) % NUM_CORES;
        apagar_confirmar = false;
        snprintf(cal_msg, sizeof(cal_msg), "clique 2x: apaga");
    }
    else if (ev == EV_CLIQUE)
    {
        if (!apagar_confirmar)
        {
            apagar_confirmar = true;
            snprintf(cal_msg, sizeof(cal_msg), "Clique de novo!");
        }
        else
        {
            calibracao_apagar(apagar_sel);
            apagar_confirmar = false;
            snprintf(cal_msg, sizeof(cal_msg), "Apagada.");
        }
    }
    snprintf(l[0], MENU_TEXTO_MAX, "Gire para escolher:");
    snprintf(l[1], MENU_TEXTO_MAX, "> %s (%s)", NOMES_DESTINO[DESTINO_DA_COR(apagar_sel)],
             cor_calibrada(apagar_sel) ? "ok" : "--");
    snprintf(l[2], MENU_TEXTO_MAX, "%s", cal_msg);
    return 3;
}

// ---------------------------------------------------------------------
//  3.4) AJUSTES (ficam na RAM; "Salvar ajustes" grava na memória)
// ---------------------------------------------------------------------
static int32_t ler_t()
{
    return ajustes.limiar_t_x10;
}
static void esc_t(int32_t v)
{
    ajustes.limiar_t_x10 = v;
}
static int32_t ler_vel()
{
    return ajustes.vel_mm_s;
}
static void esc_vel(int32_t v)
{
    ajustes.vel_mm_s = v;
}
static int32_t ler_vib()
{
    return ajustes.vib_pct;
}
static void esc_vib(int32_t v)
{
    ajustes.vib_pct = v;
}
static int32_t ler_ir_leitor()
{
    return ajustes.ir_leitor_mm;
}
static void esc_ir_leitor(int32_t v)
{
    ajustes.ir_leitor_mm = v;
}
static int32_t ler_fim()
{
    return ajustes.fim_mm;
}
static void esc_fim(int32_t v)
{
    ajustes.fim_mm = v;
}

// Funções de cada desviador K (geradas por template, uma cópia para cada K).
// K = destino (0 = Metal, 1..6 = cores). O servo do destino K está no canal
// ajustes.servo_canal[K] do PCA9685, que também se escolhe aqui.
// Ao mudar o pulso, o servo já vai para a posição: dá para ajustar olhando.
static void mostrar_servo(int k, int32_t us)
{
    if (!maquina_em_emergencia() && servos_prontos())
    {
        servo_escrever_us((uint8_t)ajustes.servo_canal[k], (uint16_t)us);
    }
}
template <int K> static int32_t ler_canal()
{
    return ajustes.servo_canal[K];
}
template <int K> static void esc_canal(int32_t v)
{
    ajustes.servo_canal[K] = v;
}
template <int K> static int32_t ler_dist()
{
    return ajustes.dist_mm[K];
}
template <int K> static void esc_dist(int32_t v)
{
    ajustes.dist_mm[K] = v;
}
template <int K> static int32_t ler_repouso()
{
    return ajustes.us_repouso[K];
}
template <int K> static void esc_repouso(int32_t v)
{
    ajustes.us_repouso[K] = v;
    mostrar_servo(K, v);
}
template <int K> static int32_t ler_desvio()
{
    return ajustes.us_desvio[K];
}
template <int K> static void esc_desvio(int32_t v)
{
    ajustes.us_desvio[K] = v;
    mostrar_servo(K, v);
}
template <int K> static void acao_testar_desviador()
{
    if (!livre_para_testar() || !servos_prontos())
    {
        return;
    }
    const uint8_t canal = (uint8_t)ajustes.servo_canal[K];
    servo_escrever_us(canal, (uint16_t)ajustes.us_desvio[K]);  // atravessa a esteira
    delay(600);
    servo_escrever_us(canal, (uint16_t)ajustes.us_repouso[K]);  // volta
    menu.aviso("Desviador testado");
}

static void acao_salvar()
{
    menu.aviso(ajustes_salvar() ? "Ajustes salvos" : "Erro ao salvar");
}

static void acao_padrao()
{
    ajustes_padrao();
    menu.aviso("Padrao: falta salvar");
}

// ---------------------------------------------------------------------
//  3.5) TESTES DE HARDWARE
// ---------------------------------------------------------------------
static int tela_entradas(int, Linhas l, int)
{
    snprintf(l[0], MENU_TEXTO_MAX, "Indutivo: %s", indutivo_bruto() ? "METAL" : "-");
    snprintf(l[1], MENU_TEXTO_MAX, "IR1234: %d%d%d%d (1=tampa)", ir_presente(1), ir_presente(2),
             ir_presente(3), ir_presente(4));
    snprintf(l[2], MENU_TEXTO_MAX, "Emergencia: %s", emergencia_ativa() ? "PARAR" : "ok");
    snprintf(l[3], MENU_TEXTO_MAX, "Enc CLK%d DT%d SW%d", encoder_clk(), encoder_dt(), encoder_sw_apertado());
    snprintf(l[4], MENU_TEXTO_MAX, "Esteira pos %ld", (long)esteira_posicao());
    return 5;
}

static int tela_as7341(int, Linhas l, int)
{
    if (!sensor_cor_pronto())
    {
        snprintf(l[0], MENU_TEXTO_MAX, "AS7341 nao responde");
        snprintf(l[1], MENU_TEXTO_MAX, "(endereco 0x39)");
        return 2;
    }
    LeituraCrua r;
    if (!sensor_cor_ler(r))
    {
        snprintf(l[0], MENU_TEXTO_MAX, "Falha na leitura");
        return 1;
    }
    snprintf(l[0], MENU_TEXTO_MAX, "F1 %u F2 %u", r.f[0], r.f[1]);
    snprintf(l[1], MENU_TEXTO_MAX, "F3 %u F4 %u", r.f[2], r.f[3]);
    snprintf(l[2], MENU_TEXTO_MAX, "F5 %u F6 %u", r.f[4], r.f[5]);
    snprintf(l[3], MENU_TEXTO_MAX, "F7 %u F8 %u", r.f[6], r.f[7]);
    snprintf(l[4], MENU_TEXTO_MAX, "CLR %u%s", r.clear, r.saturada ? " SATUROU" : "");
    return 5;
}

static int32_t ler_led()
{
    return led_iluminacao_ligado() ? 1 : 0;
}
static void esc_led(int32_t v)
{
    led_iluminacao(v != 0);
}
static int32_t ler_ganho()
{
    return sensor_cor_ganho_indice();
}
static void esc_ganho(int32_t v)
{
    sensor_cor_definir_ganho((uint8_t)v);
}

// Servo avulso
static int32_t servo_canal = 0;
static int32_t servo_pulso = SERVO_US_CENTRO;
static int32_t ler_servo_canal()
{
    return servo_canal;
}
static void esc_servo_canal(int32_t v)
{
    servo_canal = v;
}
static int32_t ler_servo_pulso()
{
    return servo_pulso;
}
static void esc_servo_pulso(int32_t v)
{
    servo_pulso = v;
    if (!maquina_em_emergencia() && servos_prontos())
    {
        servo_escrever_us((uint8_t)servo_canal, (uint16_t)v);
    }
}
static void acao_servo_centro()
{
    servo_pulso = SERVO_US_CENTRO;
    if (!livre_para_testar())
    {
        return;
    }
    if (!servos_prontos())
    {
        menu.aviso("PCA9685 nao responde");
        return;
    }
    servo_escrever_us((uint8_t)servo_canal, SERVO_US_CENTRO);
    menu.aviso("Servo no centro");
}
static void acao_servo_soltar()
{
    if (!servos_prontos())
    {
        menu.aviso("PCA9685 nao responde");
        return;
    }
    servo_desligar((uint8_t)servo_canal);
    menu.aviso("Servo solto");
}

// Esteira avulsa
static int32_t esteira_hab = 0;
static int32_t teste_mm = 50;
static int32_t ler_esteira_hab()
{
    return esteira_hab;
}
static void esc_esteira_hab(int32_t v)
{
    if (v != 0 && !livre_para_testar())
    {
        return;
    }
    esteira_hab = v;
    esteira_habilitar(v != 0);
}
static int32_t ler_teste_mm()
{
    return teste_mm;
}
static void esc_teste_mm(int32_t v)
{
    teste_mm = v;
}
static void acao_andar()
{
    if (livre_para_testar())
    {
        esteira_mover_mm((float)teste_mm);
        menu.aviso("Andando...");
    }
}
static void acao_voltar()
{
    if (livre_para_testar())
    {
        esteira_mover_mm(-(float)teste_mm);
        menu.aviso("Voltando...");
    }
}
static void acao_esteira_parar()
{
    esteira_parar_suave();
    menu.aviso("Parando...");
}

// Saídas PWM avulsas
static int32_t ler_vib1()
{
    return vibracao_percentual(1);
}
static void esc_vib1(int32_t v)
{
    if (livre_para_testar())
    {
        vibracao_definir(1, (uint8_t)v);
    }
}
static int32_t ler_vib2()
{
    return vibracao_percentual(2);
}
static void esc_vib2(int32_t v)
{
    if (livre_para_testar())
    {
        vibracao_definir(2, (uint8_t)v);
    }
}
static int32_t ler_motor_cc()
{
    return motor_cc_percentual();
}
static void esc_motor_cc(int32_t v)
{
    if (livre_para_testar())
    {
        motor_cc_definir((uint8_t)v);
    }
}

static void acao_i2c()
{
    Serial.println("\n[I2C] Varredura:");
    int achados = 0;
    for (uint8_t endereco = 1; endereco < 127; endereco++)
    {
        Wire.beginTransmission(endereco);
        if (Wire.endTransmission() == 0)
        {
            Serial.printf("  0x%02X\n", endereco);
            achados++;
        }
    }
    char texto[MENU_TEXTO_MAX];
    snprintf(texto, sizeof(texto), "I2C: %d achados", achados);
    menu.aviso(texto, 3000);
}

static void acao_parar_tudo()
{
    maquina_parar_tudo();
    esteira_hab = 0;
    menu.aviso("Tudo parado");
}

// ---------------------------------------------------------------------
//  3.6) WI-FI E E-MAIL
// ---------------------------------------------------------------------
static int32_t ler_wifi()
{
    return rede_ligada() ? 1 : 0;
}
static void esc_wifi(int32_t v)
{
    rede_ligar(v != 0);
}

static int tela_conectar(int, Linhas l, int)
{
    snprintf(l[0], MENU_TEXTO_MAX, "Rede: %s", WIFI_NOME);
    snprintf(l[1], MENU_TEXTO_MAX, "Senha: %s", WIFI_SENHA);
    snprintf(l[2], MENU_TEXTO_MAX, "Abra 192.168.4.1");
    snprintf(l[3], MENU_TEXTO_MAX, "Conectados: %d", rede_clientes());
    snprintf(l[4], MENU_TEXTO_MAX, "Wi-Fi %s", rede_ligada() ? "ligado" : "DESLIGADO");
    return 5;
}

static void acao_enviar_email()
{
    if (email_enviar_relatorio())
    {
        menu.aviso("Enviando relatorio");
    }
    else
    {
        menu.aviso(email_ocupado() ? "Ja esta enviando" : "Escolha o e-mail");
    }
}

static int tela_envio(int, Linhas l, int)
{
    snprintf(l[0], MENU_TEXTO_MAX, "Envio do relatorio:");
    snprintf(l[1], MENU_TEXTO_MAX, "%s", email_situacao());
    snprintf(l[2], MENU_TEXTO_MAX, "Para: %.15s", rede_email_atual()[0] ? rede_email_atual() : "(nenhum)");
    return 3;
}

static int tela_email(int, Linhas l, int)
{
    const char* email = rede_email_atual();
    snprintf(l[0], MENU_TEXTO_MAX, "E-mail do relatorio:");
    if (email[0] == '\0')
    {
        snprintf(l[1], MENU_TEXTO_MAX, "(nenhum escolhido)");
        snprintf(l[2], MENU_TEXTO_MAX, "Conecte no Wi-Fi do");
        snprintf(l[3], MENU_TEXTO_MAX, "ESP para escolher.");
        return 4;
    }
    // O e-mail pode ser maior que a tela: quebra em pedaços de 21 letras
    const int largura = 21;
    const int tam = (int)strlen(email);
    int n = 1;
    for (int ini = 0; ini < tam && n < 5; ini += largura, n++)
    {
        snprintf(l[n], MENU_TEXTO_MAX, "%.21s", email + ini);
    }
    return n;
}

// =====================================================================
//  4) A ÁRVORE DO MENU
//  Cada submenu é uma lista; o item "pai" aponta para ela.
// =====================================================================
static_assert(NUM_CORES == 6, "As listas abaixo têm 6 cores: ajuste MENU_CALIBRAR e MENU_DESTINOS");

static const Item MENU_SEPARAR[] = {
    item_acao("Iniciar", acao_iniciar),
    item_acao("Parar", acao_parar),
    item_vivo("Painel ao vivo", tela_painel),
};

static const Item MENU_RESULTADOS[] = {
    item_vivo("Contagem", tela_contagem),
    item_vivo("Ultima tampa", tela_ultima),
    item_acao("Relatorio no Serial", acao_relatorio_serial),
    item_acao("Zerar contagem", acao_zerar),
};

// Os itens do desviador do destino K: qual servo, onde fica e as duas posições.
// (a macro só evita repetir o mesmo texto 7 vezes; K = 0 Metal, 1..6 cores)
#define ITENS_DESVIADOR(K)                                                                                   \
    item_valor("Servo canal", ler_canal<K>, esc_canal<K>, 0, SERVOS_QTD - 1, 1),                             \
        item_valor("Distancia mm", ler_dist<K>, esc_dist<K>, 0, 3000, 5),                                    \
        item_valor("Repouso us", ler_repouso<K>, esc_repouso<K>, SERVO_US_MIN, SERVO_US_MAX, 10),            \
        item_valor("Desvio us", ler_desvio<K>, esc_desvio<K>, SERVO_US_MIN, SERVO_US_MAX, 10),               \
        item_acao("Testar desvio", acao_testar_desviador<K>), item_acao("Salvar ajustes", acao_salvar)

// Calibrar cores > <cor>: calibra a cor E configura o servo dela, tudo no mesmo lugar.
// A cor C (0..5) vai para o destino C+1 (o destino 0 é o metal).
#define ITENS_COR(C) {item_tela("Calibrar 8 tampas", tela_cal<C>), ITENS_DESVIADOR((C) + 1)}
static const Item COR_0[] = ITENS_COR(0);
static const Item COR_1[] = ITENS_COR(1);
static const Item COR_2[] = ITENS_COR(2);
static const Item COR_3[] = ITENS_COR(3);
static const Item COR_4[] = ITENS_COR(4);
static const Item COR_5[] = ITENS_COR(5);

static const Item MENU_CALIBRAR[] = {
    item_submenu(NOMES_DESTINO[1], COR_0),    item_submenu(NOMES_DESTINO[2], COR_1),
    item_submenu(NOMES_DESTINO[3], COR_2),    item_submenu(NOMES_DESTINO[4], COR_3),
    item_submenu(NOMES_DESTINO[5], COR_4),    item_submenu(NOMES_DESTINO[6], COR_5),
    item_tela("Testar leitura", tela_testar), item_vivo("Situacao", tela_situacao),
    item_tela("Apagar uma cor", tela_apagar),
};

// Ajustes > Servos e desvios > <destino>: os mesmos itens (sem calibrar; inclui o Metal)
static const Item DESVIADOR_0[] = {ITENS_DESVIADOR(0)};
static const Item DESVIADOR_1[] = {ITENS_DESVIADOR(1)};
static const Item DESVIADOR_2[] = {ITENS_DESVIADOR(2)};
static const Item DESVIADOR_3[] = {ITENS_DESVIADOR(3)};
static const Item DESVIADOR_4[] = {ITENS_DESVIADOR(4)};
static const Item DESVIADOR_5[] = {ITENS_DESVIADOR(5)};
static const Item DESVIADOR_6[] = {ITENS_DESVIADOR(6)};

static const Item MENU_DESTINOS[] = {
    item_submenu(NOMES_DESTINO[0], DESVIADOR_0), item_submenu(NOMES_DESTINO[1], DESVIADOR_1),
    item_submenu(NOMES_DESTINO[2], DESVIADOR_2), item_submenu(NOMES_DESTINO[3], DESVIADOR_3),
    item_submenu(NOMES_DESTINO[4], DESVIADOR_4), item_submenu(NOMES_DESTINO[5], DESVIADOR_5),
    item_submenu(NOMES_DESTINO[6], DESVIADOR_6),
};

static const Item MENU_AJUSTES[] = {
    item_valor("Limiar T x10", ler_t, esc_t, 10, 300, 5),
    item_valor("Velocidade mm/s", ler_vel, esc_vel, 5, 200, 5),
    item_valor("Vibracao %", ler_vib, esc_vib, 0, 100, 5),
    item_valor("IR1>leitor mm", ler_ir_leitor, esc_ir_leitor, 0, 300, 1),
    item_valor("Fim esteira mm", ler_fim, esc_fim, 50, 3000, 10),
    item_submenu("Servos e desvios", MENU_DESTINOS),
    item_acao("Salvar ajustes", acao_salvar),
    item_acao("Restaurar padrao", acao_padrao),
};

static const Item MENU_TESTE_SERVOS[] = {
    item_valor("Canal", ler_servo_canal, esc_servo_canal, 0, SERVOS_QTD - 1, 1),
    item_valor("Pulso us", ler_servo_pulso, esc_servo_pulso, SERVO_US_MIN, SERVO_US_MAX, 10),
    item_acao("Centro", acao_servo_centro),
    item_acao("Soltar servo", acao_servo_soltar),
};

static const Item MENU_TESTE_ESTEIRA[] = {
    item_valor("Habilitar", ler_esteira_hab, esc_esteira_hab, 0, 1, 1),
    item_valor("Distancia mm", ler_teste_mm, esc_teste_mm, 5, 500, 5),
    item_acao("Andar", acao_andar),
    item_acao("Voltar", acao_voltar),
    item_acao("Parar", acao_esteira_parar),
};

static const Item MENU_TESTE_PWM[] = {
    item_valor("Vibracao 1 %", ler_vib1, esc_vib1, 0, 100, 5),
    item_valor("Vibracao 2 %", ler_vib2, esc_vib2, 0, 100, 5),
    item_valor("Motor CC %", ler_motor_cc, esc_motor_cc, 0, 100, 5),
};

static const Item MENU_TESTES[] = {
    item_vivo("Entradas", tela_entradas),         item_vivo("AS7341 ao vivo", tela_as7341),
    item_valor("LED", ler_led, esc_led, 0, 1, 1), item_valor("Ganho AS7341", ler_ganho, esc_ganho, 0, 10, 1),
    item_submenu("Servos", MENU_TESTE_SERVOS),    item_submenu("Esteira", MENU_TESTE_ESTEIRA),
    item_submenu("Saidas PWM", MENU_TESTE_PWM),   item_acao("Varredura I2C", acao_i2c),
    item_acao("Parar tudo", acao_parar_tudo),
};

static const Item MENU_WIFI[] = {
    item_valor("Wi-Fi ligado", ler_wifi, esc_wifi, 0, 1, 1),
    item_vivo("Como conectar", tela_conectar),
    item_vivo("E-mail escolhido", tela_email),
    item_acao("Enviar p/ nuvem", acao_enviar_email),
    item_vivo("Situacao do envio", tela_envio),
};

static const Item MENU_RAIZ[] = {
    item_submenu("Separar", MENU_SEPARAR),         item_submenu("Resultados", MENU_RESULTADOS),
    item_submenu("Calibrar cores", MENU_CALIBRAR), item_submenu("Ajustes", MENU_AJUSTES),
    item_submenu("Testes", MENU_TESTES),           item_submenu("Wi-Fi e e-mail", MENU_WIFI),
};

// =====================================================================
//  5) INÍCIO E LOOP
// =====================================================================
static bool emergencia_anterior = false;

void interface_iniciar()
{
    encoder_iniciar();
    Tela* tela = &tela_serial;
#if USAR_OLED
    // reset = true; periphBegin = false: o Wire já foi iniciado no main (pinos 21/22, 100 kHz)
    if (oled.begin(SSD1306_SWITCHCAPVCC, I2C_ADDR_OLED, true, false))
    {
        tela = &tela_oled;
    }
    else
    {
        Serial.println("AVISO: OLED nao respondeu em 0x3C: o menu vai aparecer no Serial.");
    }
#endif
    menu.iniciar(MENU_RAIZ, sizeof(MENU_RAIZ) / sizeof(MENU_RAIZ[0]), "SEPARADORA TCC", tela);
}

void interface_loop()
{
    // Emergência: avisa na tela e ignora o encoder até ser liberada
    const bool emergencia = maquina_em_emergencia();
    if (emergencia != emergencia_anterior)
    {
        emergencia_anterior = emergencia;
        if (emergencia)
        {
            esteira_hab = 0;
            menu.aviso("EMERGENCIA!", 3600000UL);
        }
        else
        {
            menu.aviso("Emergencia liberada", 2000);
        }
    }

    const int ev = encoder_proximo_evento();
    if (ev != EV_NADA && !emergencia)
    {
        menu.evento(ev);
    }
    menu.atualizar(millis());
}
