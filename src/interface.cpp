// =====================================================================
//  interface.cpp - encoder KY-040, display OLED e a árvore do menu
//    1) encoder (giro por interrupção, botão lido no loop)
//    2) telas: como desenhar no OLED (ou no Serial, se o OLED faltar)
//    3) funções chamadas pelos itens do menu
//    4) a árvore do menu (lá embaixo: é o melhor lugar para começar a ler)
//    5) início e loop
// =====================================================================
#include "projeto.h"
#include "ui_logica.h"
#include <Wire.h>
#include "driver/gpio.h"  // gpio_get_level: leitura rápida de pino (pode ser usada na interrupção)
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

using namespace ui;

typedef char LinhasDaTela[][MENU_TAMANHO_TEXTO];  // apelido para "as linhas de texto de uma tela"

static Menu menu;

// =====================================================================
//  1) ENCODER KY-040
// =====================================================================
static DecodificadorEncoder decodificador_encoder;
static EstadoBotao botao_do_encoder;
static volatile int16_t cliques_pendentes = 0;  // cliques de giro ainda não tratados (+ direita, - esquerda)
// "Trava" para o loop e a interrupção não mexerem em cliques_pendentes ao mesmo tempo
static portMUX_TYPE trava_cliques = portMUX_INITIALIZER_UNLOCKED;

static inline uint8_t ler_estado_do_encoder()
{
    // Junta os dois pinos num número de 2 bits: (CLK << 1) | DT
    return (uint8_t)((gpio_get_level((gpio_num_t)PINO_ENCODER_CLK) << 1) |
                     gpio_get_level((gpio_num_t)PINO_ENCODER_DT));
}

// Interrupção: roda sozinha a cada mudança de CLK ou DT, mesmo no meio do loop.
// IRAM_ATTR = fica na memória rápida. Tem que ser curta: só conta o clique.
static void IRAM_ATTR interrupcao_do_encoder()
{
    const int8_t clique = encoder_decodificador_atualizar(decodificador_encoder, ler_estado_do_encoder());
    if (clique != 0)
    {
        portENTER_CRITICAL_ISR(&trava_cliques);
        int16_t novo_total = cliques_pendentes + clique;
        // Limite de 30 para não acumular demais se o loop estiver ocupado
        if (novo_total > 30)
        {
            novo_total = 30;
        }
        if (novo_total < -30)
        {
            novo_total = -30;
        }
        cliques_pendentes = novo_total;
        portEXIT_CRITICAL_ISR(&trava_cliques);
    }
}

static void encoder_iniciar()
{
    encoder_decodificador_iniciar(decodificador_encoder, ler_estado_do_encoder(), ENCODER_TRANSICOES_POR_CLIQUE,
                                  ENCODER_INVERTER_SENTIDO != 0);
    botao_iniciar(botao_do_encoder, BOTAO_TEMPO_ANTIRREPIQUE_MS, BOTAO_TEMPO_CLIQUE_LONGO_MS);
    cliques_pendentes = 0;
    // Liga a interrupção nos dois pinos, em qualquer mudança (subida ou descida)
    attachInterrupt(digitalPinToInterrupt(PINO_ENCODER_CLK), interrupcao_do_encoder, CHANGE);
    attachInterrupt(digitalPinToInterrupt(PINO_ENCODER_DT), interrupcao_do_encoder, CHANGE);
}

// Devolve o próximo evento do encoder (um por chamada) ou EVENTO_NADA
static int encoder_proximo_evento()
{
    // 1) Giro: entrega um clique de cada vez
    int16_t cliques;
    portENTER_CRITICAL(&trava_cliques);
    cliques = cliques_pendentes;
    if (cliques > 0)
    {
        cliques_pendentes = cliques - 1;
    }
    else if (cliques < 0)
    {
        cliques_pendentes = cliques + 1;
    }
    portEXIT_CRITICAL(&trava_cliques);
    if (cliques > 0)
    {
        return EVENTO_DIREITA;
    }
    if (cliques < 0)
    {
        return EVENTO_ESQUERDA;
    }

    // 2) Botão
    const int resultado_botao = botao_atualizar(botao_do_encoder, encoder_botao_apertado(), millis());
    if (resultado_botao == BOTAO_CLIQUE_CURTO)
    {
        return EVENTO_CLIQUE;
    }
    if (resultado_botao == BOTAO_CLIQUE_LONGO)
    {
        return EVENTO_CLIQUE_LONGO;
    }
    return EVENTO_NADA;
}

// =====================================================================
//  2) TELAS
// =====================================================================

// Tela no Serial Monitor (usada se o OLED não responder)
class TelaSerial : public Tela
{
public:
    void desenhar_item(const char* titulo, int posicao, int total, const char* nome_item, const char* valor,
                       bool editando, const char* rodape) override
    {
        Serial.printf("\n[%s %d/%d]  %s%s%s%s   (%s)\n", titulo, posicao, total, nome_item, valor ? " = " : "",
                      valor ? valor : "", editando ? " <- gire" : "", rodape);
    }
    void desenhar_linhas(const char* titulo, const char* const* linhas, int quantidade_linhas,
                         const char* rodape) override
    {
        Serial.printf("\n==== %s ====\n", titulo);
        for (int i = 0; i < quantidade_linhas; i++)
        {
            Serial.printf("  %s\n", linhas[i]);
        }
        Serial.printf("---- %s\n", rodape);
    }
};
static TelaSerial tela_serial;

// OLED de duas cores: as linhas 0 a 15 são amarelas e as linhas 16 a 63 são azuis.
// A faixa amarela é a mais difícil de ler, então ela mostra SÓ o título.
// Tudo o que importa fica na parte azul:
//
//    y  0 a 15   amarelo: título do menu e "posição/total"
//    y 16 a 54   azul: o item em letra grande (ou até 5 linhas pequenas)
//    y 55 a 63   azul: barra clara com a dica ("clique: ok") ou o aviso
//
// Letra tamanho 1 = 6x8 pixels; tamanho 2 = 12x16 pixels.
// O I2C sobe para 400 kHz só durante o desenho e volta para 100 kHz depois.
static Adafruit_SSD1306 display_oled(LARGURA_OLED_PIXELS, ALTURA_OLED_PIXELS, &Wire, -1, 400000UL,
                                     (uint32_t)FREQUENCIA_I2C_HZ);

static const int OLED_INICIO_PARTE_AZUL = 16;
static const int OLED_INICIO_BARRA_DA_DICA = 55;
static const int OLED_ALTURA_AREA_DO_ITEM = OLED_INICIO_BARRA_DA_DICA - OLED_INICIO_PARTE_AZUL;  // 39 pixels
static const int OLED_LETRAS_GRANDES_POR_LINHA = 10;  // 120 px / 12 px por letra
static const int OLED_LETRAS_PEQUENAS_POR_LINHA = 21; // 128 px / 6 px por letra
static const int OLED_ALTURA_LETRA_GRANDE = 16;
static const int OLED_ALTURA_LETRA_PEQUENA = 8;

// Escreve um texto centralizado. 'invertido' = letra escura num fundo claro (destaque).
static void escrever_centralizado(const char* texto, int y, int tamanho_letra, bool invertido)
{
    const int largura_texto = (int)strlen(texto) * 6 * tamanho_letra;
    int x = (LARGURA_OLED_PIXELS - largura_texto) / 2;
    if (x < 0)
    {
        x = 0;
    }
    display_oled.setTextSize(tamanho_letra);
    if (invertido)
    {
        display_oled.fillRect(x - 3, y - 1, largura_texto + 4, 8 * tamanho_letra, SSD1306_WHITE);
        display_oled.setTextColor(SSD1306_BLACK);
    }
    else
    {
        display_oled.setTextColor(SSD1306_WHITE);
    }
    display_oled.setCursor(x, y);
    display_oled.print(texto);
    display_oled.setTextColor(SSD1306_WHITE);
}

// Faixa amarela: só o título (e "posição/total" à direita), no meio da faixa
static void desenhar_titulo(const char* titulo, int posicao, int total)
{
    char texto_posicao[24] = "";
    if (total > 0)
    {
        snprintf(texto_posicao, sizeof(texto_posicao), "%d/%d", posicao, total);
    }
    const int letras_que_cabem_no_titulo = OLED_LETRAS_PEQUENAS_POR_LINHA - (int)strlen(texto_posicao) - 1;
    const int y_do_titulo = (OLED_INICIO_PARTE_AZUL - OLED_ALTURA_LETRA_PEQUENA) / 2;  // 4: no meio da faixa
    display_oled.setTextSize(1);
    display_oled.setTextColor(SSD1306_WHITE);
    display_oled.setCursor(0, y_do_titulo);
    display_oled.printf("%.*s", letras_que_cabem_no_titulo, titulo);  // corta o título se for grande
    if (texto_posicao[0] != '\0')
    {
        display_oled.setCursor(LARGURA_OLED_PIXELS - 6 * (int)strlen(texto_posicao), y_do_titulo);
        display_oled.print(texto_posicao);
    }
}

// Barra clara no rodapé: a dica do que fazer ou o aviso (ex.: "Ajustes salvos")
static void desenhar_barra_da_dica(const char* dica)
{
    char texto[OLED_LETRAS_PEQUENAS_POR_LINHA + 1];
    snprintf(texto, sizeof(texto), "%s", dica);  // corta se passar de 21 letras
    display_oled.fillRect(0, OLED_INICIO_BARRA_DA_DICA, LARGURA_OLED_PIXELS,
                          ALTURA_OLED_PIXELS - OLED_INICIO_BARRA_DA_DICA, SSD1306_WHITE);
    const int x = (LARGURA_OLED_PIXELS - 6 * (int)strlen(texto)) / 2;
    display_oled.setTextSize(1);
    display_oled.setTextColor(SSD1306_BLACK);  // letra escura na barra clara
    display_oled.setCursor(x, OLED_INICIO_BARRA_DA_DICA + 1);
    display_oled.print(texto);
    display_oled.setTextColor(SSD1306_WHITE);
}

// Y da primeira linha para centralizar 'altura_total' pixels na área do item
static int y_para_centralizar(int altura_total)
{
    return OLED_INICIO_PARTE_AZUL + (OLED_ALTURA_AREA_DO_ITEM - altura_total) / 2;
}

class TelaOled : public Tela
{
public:
    // Carrossel: um item por vez, em letra grande
    void desenhar_item(const char* titulo, int posicao, int total, const char* nome_item, const char* valor,
                       bool editando, const char* rodape) override
    {
        display_oled.clearDisplay();
        display_oled.setTextWrap(false);
        desenhar_titulo(titulo, posicao, total);

        // Cabem 2 linhas grandes. Com valor: 1 para o nome e 1 para o valor.
        const int linhas_grandes_para_o_nome = (valor != nullptr) ? 1 : 2;
        char linhas_do_nome[3][MENU_TAMANHO_TEXTO];
        const int linhas_usadas =
            quebrar_texto_em_linhas(nome_item, OLED_LETRAS_GRANDES_POR_LINHA, linhas_do_nome, 3);
        const bool nome_cabe_em_letra_grande = linhas_usadas <= linhas_grandes_para_o_nome;

        if (nome_cabe_em_letra_grande)
        {
            const int quantidade_linhas = linhas_usadas + (valor != nullptr ? 1 : 0);
            const int y_inicial = y_para_centralizar(OLED_ALTURA_LETRA_GRANDE * quantidade_linhas);
            for (int i = 0; i < linhas_usadas; i++)
            {
                escrever_centralizado(linhas_do_nome[i], y_inicial + OLED_ALTURA_LETRA_GRANDE * i, 2, false);
            }
            if (valor != nullptr)
            {
                escrever_centralizado(valor, y_inicial + OLED_ALTURA_LETRA_GRANDE * linhas_usadas, 2, editando);
            }
        }
        else
        {
            // Nome comprido: vai em letra pequena (1 linha) e o valor continua grande embaixo
            char nome_curto[OLED_LETRAS_PEQUENAS_POR_LINHA + 1];
            snprintf(nome_curto, sizeof(nome_curto), "%s", nome_item);
            const int altura_valor = (valor != nullptr) ? OLED_ALTURA_LETRA_GRANDE + 4 : 0;  // +4 = espaço
            const int y_inicial = y_para_centralizar(OLED_ALTURA_LETRA_PEQUENA + altura_valor);
            escrever_centralizado(nome_curto, y_inicial, 1, false);
            if (valor != nullptr)
            {
                escrever_centralizado(valor, y_inicial + OLED_ALTURA_LETRA_PEQUENA + 4, 2, editando);
            }
        }

        // Setinhas nos lados: indicam que girando aparece outro item
        if (total > 1 && !editando)
        {
            const int y_meio = OLED_INICIO_PARTE_AZUL + OLED_ALTURA_AREA_DO_ITEM / 2;
            display_oled.fillTriangle(0, y_meio, 3, y_meio - 4, 3, y_meio + 4, SSD1306_WHITE);
            display_oled.fillTriangle(127, y_meio, 124, y_meio - 4, 124, y_meio + 4, SSD1306_WHITE);
        }
        desenhar_barra_da_dica(rodape);
        display_oled.display();  // manda o desenho para o display
    }

    // Tela de texto: até 5 linhas pequenas (ou letra grande, se forem 1 ou 2 linhas curtas)
    void desenhar_linhas(const char* titulo, const char* const* linhas, int quantidade_linhas,
                         const char* rodape) override
    {
        display_oled.clearDisplay();
        display_oled.setTextWrap(false);
        desenhar_titulo(titulo, 0, 0);
        bool usar_letra_grande = (quantidade_linhas > 0 && quantidade_linhas <= 2);
        for (int i = 0; i < quantidade_linhas; i++)
        {
            if ((int)strlen(linhas[i]) > OLED_LETRAS_GRANDES_POR_LINHA)
            {
                usar_letra_grande = false;  // alguma linha não cabe em letra grande
            }
        }
        if (usar_letra_grande)
        {
            const int y_inicial = y_para_centralizar(OLED_ALTURA_LETRA_GRANDE * quantidade_linhas);
            for (int i = 0; i < quantidade_linhas; i++)
            {
                escrever_centralizado(linhas[i], y_inicial + OLED_ALTURA_LETRA_GRANDE * i, 2, false);
            }
        }
        else
        {
            // 5 linhas de 8 pixels cabem certinho entre a faixa amarela e a barra da dica
            display_oled.setTextSize(1);
            for (int i = 0; i < quantidade_linhas; i++)
            {
                display_oled.setCursor(0, OLED_INICIO_PARTE_AZUL + OLED_ALTURA_LETRA_PEQUENA * i);
                display_oled.print(linhas[i]);
            }
        }
        desenhar_barra_da_dica(rodape);
        display_oled.display();
    }
};
static TelaOled tela_oled;

// =====================================================================
//  3) FUNÇÕES DO MENU
// =====================================================================

// Testes manuais não podem brigar com a separação nem com a emergência
static bool livre_para_testar()
{
    if (maquina_em_emergencia())
    {
        menu.mostrar_aviso("Emergencia ativa!");
        return false;
    }
    if (separacao_esta_rodando())
    {
        menu.mostrar_aviso("Pare a separacao");
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------
//  3.1) SEPARAR
// ---------------------------------------------------------------------
static int quantidade_cores_calibradas()
{
    int quantidade = 0;
    for (int cor = 0; cor < QUANTIDADE_CORES; cor++)
    {
        if (cor_esta_calibrada(cor))
        {
            quantidade++;
        }
    }
    return quantidade;
}

static void acao_iniciar_separacao()
{
    if (maquina_em_emergencia())
    {
        menu.mostrar_aviso("Emergencia ativa!");
        return;
    }
    const int destino_repetido = destino_com_servo_repetido();
    if (destino_repetido >= 0)
    {
        char texto[MENU_TAMANHO_TEXTO];
        snprintf(texto, sizeof(texto), "Servo igual: %s", NOME_DO_DESTINO[destino_repetido]);
        menu.mostrar_aviso(texto, 4000);
        return;
    }
    separacao_iniciar();
    menu.mostrar_aviso(quantidade_cores_calibradas() ? "Separando..." : "Separando SEM cores");
}

static void acao_parar_separacao()
{
    separacao_parar();
    menu.mostrar_aviso("Parando...");
}

static int tela_painel_ao_vivo(int, LinhasDaTela linhas, int)
{
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "%s", separacao_texto_do_estado());
    snprintf(linhas[1], MENU_TAMANHO_TEXTO, "Na esteira: %d", separacao_tampas_na_esteira());
    snprintf(linhas[2], MENU_TAMANHO_TEXTO, "Ultima: %s",
             existe_ultima_tampa() ? NOME_DO_DESTINO[ultima_tampa_lida().destino] : "-");
    snprintf(linhas[3], MENU_TAMANHO_TEXTO, "Total: %lu", (unsigned long)contagem_total());
    snprintf(linhas[4], MENU_TAMANHO_TEXTO, "%ldmm/s vib %ld%%", (long)ajustes.velocidade_esteira_mm_s,
             (long)ajustes.potencia_vibracao_percentual);
    return 5;
}

// ---------------------------------------------------------------------
//  3.2) RESULTADOS
// ---------------------------------------------------------------------
static_assert(QUANTIDADE_DESTINOS == 8, "A tela de contagem mostra 8 destinos: ajuste tela_contagem()");

static int tela_contagem(int, LinhasDaTela linhas, int)
{
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Total %lu ciclo %lums", (unsigned long)contagem_total(),
             (unsigned long)tempo_medio_do_ciclo_ms());
    // Duas colunas por linha: "Nome(5 letras) contagem | Nome contagem"
    const int ordem_dos_destinos[8] = {DESTINO_METAL, DESTINO_INDEFINIDA, 1, 2, 3, 4, 5, 6};
    for (int linha = 0; linha < 4; linha++)
    {
        const int destino_esquerda = ordem_dos_destinos[2 * linha];
        const int destino_direita = ordem_dos_destinos[2 * linha + 1];
        snprintf(linhas[1 + linha], MENU_TAMANHO_TEXTO, "%-5.5s%3lu | %-5.5s%3lu", NOME_DO_DESTINO[destino_esquerda],
                 (unsigned long)contagem_do_destino(destino_esquerda), NOME_DO_DESTINO[destino_direita],
                 (unsigned long)contagem_do_destino(destino_direita));
    }
    return 5;
}

// Mostra o resultado de uma tampa em 5 linhas (usado em "Ultima tampa" e "Testar leitura")
static int mostrar_resultado(const ResultadoDaTampa& resultado, LinhasDaTela linhas)
{
    if (!resultado.leitura_ok)
    {
        snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Falha na leitura");
        snprintf(linhas[1], MENU_TAMANHO_TEXTO, "do sensor de cor");
        snprintf(linhas[2], MENU_TAMANHO_TEXTO, "Metal: %s", resultado.tem_metal ? "SIM" : "nao");
        return 3;
    }
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "-> %s", NOME_DO_DESTINO[resultado.destino]);
    if (resultado.decisao.cor_mais_parecida >= 0)
    {
        snprintf(linhas[1], MENU_TAMANHO_TEXTO, "Perto: %s",
                 NOME_DO_DESTINO[DESTINO_DA_COR(resultado.decisao.cor_mais_parecida)]);
        if (resultado.decisao.segunda_distancia < 1e29f)
        {
            snprintf(linhas[2], MENU_TAMANHO_TEXTO, "D=%.1f 2a=%.1f", resultado.decisao.menor_distancia,
                     resultado.decisao.segunda_distancia);
        }
        else
        {
            snprintf(linhas[2], MENU_TAMANHO_TEXTO, "D=%.1f T=%.1f", resultado.decisao.menor_distancia,
                     ajustes.limiar_cor_T_vezes_10 / 10.0f);
        }
    }
    else
    {
        snprintf(linhas[1], MENU_TAMANHO_TEXTO, "Nenhuma cor");
        snprintf(linhas[2], MENU_TAMANHO_TEXTO, "calibrada");
    }
    snprintf(linhas[3], MENU_TAMANHO_TEXTO, "Metal:%s B=%.0f%s", resultado.tem_metal ? "SIM" : "nao",
             resultado.medida.brilho_total, resultado.medida.saturou ? " SAT" : "");
    snprintf(linhas[4], MENU_TAMANHO_TEXTO, "%s", texto_do_motivo(resultado.decisao.motivo));
    return 5;
}

static int tela_ultima_tampa(int, LinhasDaTela linhas, int)
{
    if (!existe_ultima_tampa())
    {
        snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Nenhuma tampa ainda");
        return 1;
    }
    return mostrar_resultado(ultima_tampa_lida(), linhas);
}

static void acao_zerar_contagem()
{
    contagem_zerar();
    menu.mostrar_aviso("Contagem zerada");
}

static void acao_relatorio_no_serial()
{
    relatorio_imprimir_no_serial();
    menu.mostrar_aviso("Enviado ao Serial");
}

// ---------------------------------------------------------------------
//  3.3) CALIBRAR CORES
// ---------------------------------------------------------------------
// Primeiro o usuário escolhe a COR no item "Cor"; depois os outros itens
// (calibrar, apagar) trabalham com essa cor escolhida.
static int32_t cor_escolhida = 0;  // 0 = Branca, 1 = Azul ... (ordem do NOME_DO_DESTINO, sem o Metal)
static int32_t ler_cor_escolhida() { return cor_escolhida; }
static void escrever_cor_escolhida(int32_t nova_cor) { cor_escolhida = nova_cor; }

static char mensagem_calibracao[MENU_TAMANHO_TEXTO];

// Tela de calibração da cor escolhida: cada clique mede uma tampa
static int tela_calibrar_cor(int evento, LinhasDaTela linhas, int)
{
    if (evento == EVENTO_ENTRAR)
    {
        separacao_parar();  // calibra com a esteira parada
        calibracao_comecar(cor_escolhida);
        led_iluminacao_ligar(true);
        snprintf(mensagem_calibracao, sizeof(mensagem_calibracao), "Ponha a tampa");
    }
    else if (evento == EVENTO_CLIQUE)
    {
        calibracao_medir_uma_amostra(mensagem_calibracao, sizeof(mensagem_calibracao));
    }
    else if (evento == EVENTO_SAIR)
    {
        led_iluminacao_ligar(false);
    }
    const char* nome_cor = NOME_DO_DESTINO[DESTINO_DA_COR(cor_escolhida)];
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "%s: %s", nome_cor,
             cor_esta_calibrada(cor_escolhida) ? "calibrada" : "sem calib.");
    snprintf(linhas[1], MENU_TAMANHO_TEXTO, "Amostra %d de %d", calibracao_amostras_ja_medidas(),
             AMOSTRAS_PARA_CALIBRAR_COR);
    snprintf(linhas[2], MENU_TAMANHO_TEXTO, "%s", mensagem_calibracao);
    snprintf(linhas[3], MENU_TAMANHO_TEXTO, "Troque/gire a tampa");
    snprintf(linhas[4], MENU_TAMANHO_TEXTO, "e clique para medir");
    return 5;
}

// Testar leitura: mede a tampa sob o sensor e mostra a decisão (não mexe na esteira)
static ResultadoDaTampa resultado_do_teste;
static bool tem_resultado_do_teste = false;

static int tela_testar_leitura(int evento, LinhasDaTela linhas, int)
{
    if (evento == EVENTO_ENTRAR)
    {
        separacao_parar();
        tem_resultado_do_teste = false;
    }
    else if (evento == EVENTO_CLIQUE)
    {
        classificar_tampa_sob_sensor(resultado_do_teste);
        tem_resultado_do_teste = true;
    }
    if (!tem_resultado_do_teste)
    {
        snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Ponha uma tampa sob");
        snprintf(linhas[1], MENU_TAMANHO_TEXTO, "o sensor e clique.");
        snprintf(linhas[2], MENU_TAMANHO_TEXTO, "Cores calibradas: %d", quantidade_cores_calibradas());
        return 3;
    }
    return mostrar_resultado(resultado_do_teste, linhas);
}

static int tela_situacao_das_cores(int, LinhasDaTela linhas, int)
{
    // Duas cores por linha: "Branca  ok Azul    --"
    for (int linha = 0; linha < 3; linha++)
    {
        const int cor_a = 2 * linha;
        const int cor_b = 2 * linha + 1;
        snprintf(linhas[linha], MENU_TAMANHO_TEXTO, "%-8.8s%2s %-8.8s%2s", NOME_DO_DESTINO[DESTINO_DA_COR(cor_a)],
                 cor_esta_calibrada(cor_a) ? "ok" : "--", NOME_DO_DESTINO[DESTINO_DA_COR(cor_b)],
                 cor_esta_calibrada(cor_b) ? "ok" : "--");
    }
    snprintf(linhas[3], MENU_TAMANHO_TEXTO, "Calibradas: %d de %d", quantidade_cores_calibradas(), QUANTIDADE_CORES);
    snprintf(linhas[4], MENU_TAMANHO_TEXTO, "Limiar T = %.1f", ajustes.limiar_cor_T_vezes_10 / 10.0f);
    return 5;
}

// Apaga a calibração da cor escolhida. Pede um 2º clique em até 3 segundos,
// para não apagar sem querer.
static void acao_apagar_cor_escolhida()
{
    static uint32_t momento_primeiro_clique_ms = 0;  // "static": lembra entre um clique e outro
    const bool segundo_clique = momento_primeiro_clique_ms != 0 && millis() - momento_primeiro_clique_ms < 3000;
    if (!segundo_clique)
    {
        momento_primeiro_clique_ms = millis();
        menu.mostrar_aviso("Clique de novo:apaga", 3000);
        return;
    }
    momento_primeiro_clique_ms = 0;
    calibracao_apagar_cor(cor_escolhida);
    menu.mostrar_aviso("Cor apagada");
}

// ---------------------------------------------------------------------
//  3.4) AJUSTES
//  Cada número do menu precisa de uma função que LÊ e outra que ESCREVE.
//  Os valores ficam na RAM; o item "Salvar ajustes" grava na memória.
// ---------------------------------------------------------------------
static int32_t ler_limiar_T()            { return ajustes.limiar_cor_T_vezes_10; }
static void escrever_limiar_T(int32_t v) { ajustes.limiar_cor_T_vezes_10 = v; }
static int32_t ler_velocidade()            { return ajustes.velocidade_esteira_mm_s; }
static void escrever_velocidade(int32_t v) { ajustes.velocidade_esteira_mm_s = v; }
static int32_t ler_vibracao()              { return ajustes.potencia_vibracao_percentual; }
static void escrever_vibracao(int32_t v)   { ajustes.potencia_vibracao_percentual = v; }
static int32_t ler_leitor_ate_fim()            { return ajustes.distancia_leitor_ate_fim_mm; }
static void escrever_leitor_ate_fim(int32_t v) { ajustes.distancia_leitor_ate_fim_mm = v; }

// Sensores IR: qual dos 4 conectores é o de ENTRADA e qual é o de SAÍDA.
// No menu, a entrada aparece como "IR1".."IR4" (posição 0 a 3 da lista) e
// a saída como "nao usa","IR1".."IR4" (posição 0 a 4: 0 = não usa).
static int32_t ler_ir_entrada() { return ajustes.sensor_ir_entrada - 1; }        // IR1 -> posição 0
static void escrever_ir_entrada(int32_t posicao) { ajustes.sensor_ir_entrada = posicao + 1; }
static int32_t ler_ir_saida() { return ajustes.sensor_ir_saida; }                // 0 = não usa
static void escrever_ir_saida(int32_t posicao) { ajustes.sensor_ir_saida = posicao; }
static int32_t ler_distancia_ir_entrada()            { return ajustes.distancia_ir_entrada_ate_leitor_mm; }
static void escrever_distancia_ir_entrada(int32_t v) { ajustes.distancia_ir_entrada_ate_leitor_mm = v; }

// Tela ao vivo: mostra o que cada IR escolhido está vendo e a contagem do fim
static int tela_sensores_ir(int, LinhasDaTela linhas, int)
{
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Entrada IR%ld: %s", (long)ajustes.sensor_ir_entrada,
             sensor_ir_ve_tampa((uint8_t)ajustes.sensor_ir_entrada) ? "TAMPA" : "vazio");
    if (ajustes.sensor_ir_saida == 0)
    {
        snprintf(linhas[1], MENU_TAMANHO_TEXTO, "Saida: nao usa");
        return 2;
    }
    if (ajustes.sensor_ir_saida == ajustes.sensor_ir_entrada)
    {
        snprintf(linhas[1], MENU_TAMANHO_TEXTO, "Saida = entrada: ERRO");
        return 2;
    }
    snprintf(linhas[1], MENU_TAMANHO_TEXTO, "Saida   IR%ld: %s", (long)ajustes.sensor_ir_saida,
             sensor_ir_ve_tampa((uint8_t)ajustes.sensor_ir_saida) ? "TAMPA" : "vazio");
    // Só as Indefinidas deveriam chegar ao fim: o que passar disso é desvio que falhou
    const long chegaram = (long)(contagem_chegaram_ao_fim() % 100000);  // % 100000: no máximo 5 dígitos na tela
    const long deveriam = (long)(contagem_do_destino(DESTINO_INDEFINIDA) % 100000);
    snprintf(linhas[2], MENU_TAMANHO_TEXTO, "Chegaram no fim: %ld", chegaram);
    snprintf(linhas[3], MENU_TAMANHO_TEXTO, "Indefinidas: %ld", deveriam);
    snprintf(linhas[4], MENU_TAMANHO_TEXTO, "Desvio falhou: %ld", chegaram > deveriam ? chegaram - deveriam : 0L);
    return 5;
}

// Desviadores: primeiro o usuário escolhe o DESTINO (Metal, Branca, Azul...) no
// item "Destino"; os itens de baixo mostram e mudam os ajustes desse destino.
static int32_t destino_em_edicao = 0;  // 0 = Metal, 1 = Branca ... 6 = Amarela
static int32_t ler_destino_em_edicao() { return destino_em_edicao; }
static void escrever_destino_em_edicao(int32_t novo_destino) { destino_em_edicao = novo_destino; }

// Leva o servo do destino em edição até o pulso dado (para ajustar olhando o desviador)
static void mover_servo_em_edicao(int32_t pulso_us)
{
    if (!maquina_em_emergencia() && servos_estao_prontos())
    {
        servo_mover_para_pulso((uint8_t)ajustes.canal_servo_do_destino[destino_em_edicao], (uint16_t)pulso_us);
    }
}

static int32_t ler_canal_servo() { return ajustes.canal_servo_do_destino[destino_em_edicao]; }
static void escrever_canal_servo(int32_t v) { ajustes.canal_servo_do_destino[destino_em_edicao] = v; }

static int32_t ler_distancia_desviador() { return ajustes.distancia_leitor_ate_desviador_mm[destino_em_edicao]; }
static void escrever_distancia_desviador(int32_t v) { ajustes.distancia_leitor_ate_desviador_mm[destino_em_edicao] = v; }

// FECHADO = desviador fora da esteira (a tampa passa reto)
// ABERTO  = desviador atravessado na esteira (a tampa cai na caixa)
// Enquanto você gira o encoder, o servo vai junto: ajuste olhando o desviador.
static int32_t ler_pulso_fechado() { return ajustes.pulso_servo_fechado_us[destino_em_edicao]; }
static void escrever_pulso_fechado(int32_t v)
{
    ajustes.pulso_servo_fechado_us[destino_em_edicao] = v;
    mover_servo_em_edicao(v);  // o servo acompanha enquanto gira o encoder
}

static int32_t ler_pulso_aberto() { return ajustes.pulso_servo_aberto_us[destino_em_edicao]; }
static void escrever_pulso_aberto(int32_t v)
{
    ajustes.pulso_servo_aberto_us[destino_em_edicao] = v;
    mover_servo_em_edicao(v);
}

// Abre o desviador e fecha de novo, para conferir as duas posições
static void acao_testar_desviador()
{
    if (!livre_para_testar() || !servos_estao_prontos())
    {
        return;
    }
    mover_servo_em_edicao(ajustes.pulso_servo_aberto_us[destino_em_edicao]);   // abre (atravessa a esteira)
    delay(600);
    mover_servo_em_edicao(ajustes.pulso_servo_fechado_us[destino_em_edicao]);  // fecha (volta para fora)
    menu.mostrar_aviso("Desviador testado");
}

static void acao_salvar_ajustes()
{
    menu.mostrar_aviso(ajustes_salvar_na_memoria() ? "Ajustes salvos" : "Erro ao salvar");
}

static void acao_restaurar_padrao()
{
    ajustes_restaurar_padrao();
    menu.mostrar_aviso("Padrao: falta salvar");
}

// ---------------------------------------------------------------------
//  3.5) ROLO DA ESTEIRA (raio, teste de 1 volta e calibração pela régua)
// ---------------------------------------------------------------------
static int32_t ler_raio_rolo() { return ajustes.raio_rolo_decimos_mm; }
static void escrever_raio_rolo(int32_t v) { ajustes.raio_rolo_decimos_mm = v; }

// Tela viva: mostra as contas com o raio atual
static int tela_informacoes_rolo(int, LinhasDaTela linhas, int)
{
    const float raio_mm = ajustes.raio_rolo_decimos_mm / 10.0f;
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Raio: %.1f mm", raio_mm);
    snprintf(linhas[1], MENU_TAMANHO_TEXTO, "1 volta = %.1f mm", 2.0f * PI * raio_mm);
    snprintf(linhas[2], MENU_TAMANHO_TEXTO, "1 micropasso=%.4fmm", milimetros_por_micropasso());
    snprintf(linhas[3], MENU_TAMANHO_TEXTO, "%d micropassos/volta", MICROPASSOS_POR_VOLTA_DO_ROLO);
    snprintf(linhas[4], MENU_TAMANHO_TEXTO, "Separando: %ld mm/s", (long)ajustes.velocidade_esteira_mm_s);
    return 5;
}

// Gira o rolo exatamente uma volta. Meça com a régua quanto a esteira andou:
// deveria ser 2 × π × raio.
static void acao_girar_uma_volta()
{
    if (!livre_para_testar())
    {
        return;
    }
    esteira_andar_micropassos(MICROPASSOS_POR_VOLTA_DO_ROLO);
    char texto[MENU_TAMANHO_TEXTO];
    snprintf(texto, sizeof(texto), "1 volta=%.1fmm?", 2.0f * PI * (ajustes.raio_rolo_decimos_mm / 10.0f));
    menu.mostrar_aviso(texto, 5000);
}

// Calibração pela régua, em 3 etapas:
//   1) marque a esteira e clique: ela anda DISTANCIA_CALIBRACAO_ROLO_MM "teóricos";
//   2) meça quanto andou de verdade e gire até mostrar esse número; clique;
//   3) o ESP calcula o raio novo e salva.
// A conta: se mandamos andar 500 mm e andou 520 mm, cada volta anda mais do
// que achávamos, então o raio real é maior:  raio_novo = raio_atual × 520 / 500
enum EtapaCalibracaoRolo
{
    ETAPA_ESPERANDO_INICIO,
    ETAPA_ESTEIRA_ANDANDO,
    ETAPA_DIGITANDO_MEDIDA,
    ETAPA_TERMINADO
};
static int etapa_calibracao_rolo = ETAPA_ESPERANDO_INICIO;
static int32_t distancia_medida_na_regua_mm = DISTANCIA_CALIBRACAO_ROLO_MM;

static int tela_calibrar_rolo_com_regua(int evento, LinhasDaTela linhas, int)
{
    if (evento == EVENTO_ENTRAR)
    {
        etapa_calibracao_rolo = ETAPA_ESPERANDO_INICIO;
        distancia_medida_na_regua_mm = DISTANCIA_CALIBRACAO_ROLO_MM;
    }
    else if (evento == EVENTO_SAIR)
    {
        esteira_parar_com_rampa();  // saiu no meio: para a esteira
    }

    switch (etapa_calibracao_rolo)
    {
        case ETAPA_ESPERANDO_INICIO:
            if (evento == EVENTO_CLIQUE && livre_para_testar())
            {
                esteira_andar_milimetros((float)DISTANCIA_CALIBRACAO_ROLO_MM);
                etapa_calibracao_rolo = ETAPA_ESTEIRA_ANDANDO;
            }
            snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Marque a esteira com");
            snprintf(linhas[1], MENU_TAMANHO_TEXTO, "caneta na regua.");
            snprintf(linhas[2], MENU_TAMANHO_TEXTO, "Clique: anda %d mm", DISTANCIA_CALIBRACAO_ROLO_MM);
            snprintf(linhas[3], MENU_TAMANHO_TEXTO, "Raio atual: %.1f mm", ajustes.raio_rolo_decimos_mm / 10.0f);
            return 4;

        case ETAPA_ESTEIRA_ANDANDO:
            if (!esteira_esta_andando())
            {
                etapa_calibracao_rolo = ETAPA_DIGITANDO_MEDIDA;  // parou: hora de medir
            }
            snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Andando...");
            return 1;

        case ETAPA_DIGITANDO_MEDIDA:
            if (evento == EVENTO_DIREITA)
            {
                distancia_medida_na_regua_mm++;
            }
            else if (evento == EVENTO_ESQUERDA && distancia_medida_na_regua_mm > 1)
            {
                distancia_medida_na_regua_mm--;
            }
            else if (evento == EVENTO_CLIQUE)
            {
                // Regra de três: raio_novo = raio_atual × medido / mandado
                int32_t raio_novo = (int32_t)lroundf((float)ajustes.raio_rolo_decimos_mm *
                                                     (float)distancia_medida_na_regua_mm /
                                                     (float)DISTANCIA_CALIBRACAO_ROLO_MM);
                raio_novo = constrain(raio_novo, RAIO_ROLO_MINIMO_DECIMOS_MM, RAIO_ROLO_MAXIMO_DECIMOS_MM);
                ajustes.raio_rolo_decimos_mm = raio_novo;
                ajustes_salvar_na_memoria();
                etapa_calibracao_rolo = ETAPA_TERMINADO;
            }
            snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Quanto andou na");
            snprintf(linhas[1], MENU_TAMANHO_TEXTO, "regua? (gire)");
            snprintf(linhas[2], MENU_TAMANHO_TEXTO, "Medido: %ld mm", (long)distancia_medida_na_regua_mm);
            snprintf(linhas[3], MENU_TAMANHO_TEXTO, "Clique para calcular");
            return 4;

        default:  // ETAPA_TERMINADO
            if (evento == EVENTO_CLIQUE)
            {
                etapa_calibracao_rolo = ETAPA_ESPERANDO_INICIO;  // clique: faz de novo para conferir
            }
            snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Raio novo: %.1f mm", ajustes.raio_rolo_decimos_mm / 10.0f);
            snprintf(linhas[1], MENU_TAMANHO_TEXTO, "SALVO na memoria!");
            snprintf(linhas[2], MENU_TAMANHO_TEXTO, "Clique: conferir de");
            snprintf(linhas[3], MENU_TAMANHO_TEXTO, "novo. Segure: sair");
            return 4;
    }
}

// ---------------------------------------------------------------------
//  3.6) TESTES DE HARDWARE
// ---------------------------------------------------------------------
static int tela_entradas(int, LinhasDaTela linhas, int)
{
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Indutivo: %s", sensor_indutivo_leitura_unica() ? "METAL" : "-");
    snprintf(linhas[1], MENU_TAMANHO_TEXTO, "IR1234: %d%d%d%d (1=tampa)", sensor_ir_ve_tampa(1), sensor_ir_ve_tampa(2),
             sensor_ir_ve_tampa(3), sensor_ir_ve_tampa(4));
    snprintf(linhas[2], MENU_TAMANHO_TEXTO, "Emergencia: %s", botao_emergencia_leitura_unica() ? "PARAR" : "ok");
    snprintf(linhas[3], MENU_TAMANHO_TEXTO, "Enc CLK%d DT%d SW%d", encoder_pino_clk(), encoder_pino_dt(),
             encoder_botao_apertado());
    snprintf(linhas[4], MENU_TAMANHO_TEXTO, "Esteira pos %ld", (long)esteira_posicao_atual());
    return 5;
}

static int tela_sensor_cor_ao_vivo(int, LinhasDaTela linhas, int)
{
    if (!sensor_cor_esta_pronto())
    {
        snprintf(linhas[0], MENU_TAMANHO_TEXTO, "AS7341 nao responde");
        snprintf(linhas[1], MENU_TAMANHO_TEXTO, "(endereco 0x39)");
        return 2;
    }
    LeituraSensorCor leitura;
    if (!sensor_cor_fazer_leitura(leitura))
    {
        snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Falha na leitura");
        return 1;
    }
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "F1 %u F2 %u", leitura.canais_f1_a_f8[0], leitura.canais_f1_a_f8[1]);
    snprintf(linhas[1], MENU_TAMANHO_TEXTO, "F3 %u F4 %u", leitura.canais_f1_a_f8[2], leitura.canais_f1_a_f8[3]);
    snprintf(linhas[2], MENU_TAMANHO_TEXTO, "F5 %u F6 %u", leitura.canais_f1_a_f8[4], leitura.canais_f1_a_f8[5]);
    snprintf(linhas[3], MENU_TAMANHO_TEXTO, "F7 %u F8 %u", leitura.canais_f1_a_f8[6], leitura.canais_f1_a_f8[7]);
    snprintf(linhas[4], MENU_TAMANHO_TEXTO, "CLR %u%s", leitura.canal_clear, leitura.saturou ? " SATUROU" : "");
    return 5;
}

static int32_t ler_led()             { return led_iluminacao_esta_ligado() ? 1 : 0; }
static void escrever_led(int32_t v)  { led_iluminacao_ligar(v != 0); }
static int32_t ler_ganho()            { return sensor_cor_indice_ganho(); }
static void escrever_ganho(int32_t v) { sensor_cor_definir_ganho((uint8_t)v); }

// Servo avulso (para testar um canal qualquer)
static int32_t canal_servo_teste = 0;
static int32_t pulso_servo_teste = SERVO_PULSO_CENTRO_US;
static int32_t ler_canal_servo_teste()            { return canal_servo_teste; }
static void escrever_canal_servo_teste(int32_t v) { canal_servo_teste = v; }
static int32_t ler_pulso_servo_teste()            { return pulso_servo_teste; }
static void escrever_pulso_servo_teste(int32_t v)
{
    pulso_servo_teste = v;
    if (!maquina_em_emergencia() && servos_estao_prontos())
    {
        servo_mover_para_pulso((uint8_t)canal_servo_teste, (uint16_t)v);  // o servo acompanha o giro
    }
}
static void acao_servo_no_centro()
{
    pulso_servo_teste = SERVO_PULSO_CENTRO_US;
    if (!livre_para_testar())
    {
        return;
    }
    if (!servos_estao_prontos())
    {
        menu.mostrar_aviso("PCA9685 nao responde");
        return;
    }
    servo_mover_para_pulso((uint8_t)canal_servo_teste, SERVO_PULSO_CENTRO_US);
    menu.mostrar_aviso("Servo no centro");
}
static void acao_soltar_servo()
{
    if (!servos_estao_prontos())
    {
        menu.mostrar_aviso("PCA9685 nao responde");
        return;
    }
    servo_soltar((uint8_t)canal_servo_teste);
    menu.mostrar_aviso("Servo solto");
}

// Esteira avulsa
static int32_t motor_esteira_energizado = 0;
static int32_t distancia_teste_esteira_mm = 50;
static int32_t ler_motor_energizado() { return motor_esteira_energizado; }
static void escrever_motor_energizado(int32_t v)
{
    if (v != 0 && !livre_para_testar())
    {
        return;
    }
    motor_esteira_energizado = v;
    esteira_energizar_motor(v != 0);
}
static int32_t ler_distancia_teste()            { return distancia_teste_esteira_mm; }
static void escrever_distancia_teste(int32_t v) { distancia_teste_esteira_mm = v; }
static void acao_esteira_andar()
{
    if (livre_para_testar())
    {
        esteira_andar_milimetros((float)distancia_teste_esteira_mm);
        menu.mostrar_aviso("Andando...");
    }
}
static void acao_esteira_voltar()
{
    if (livre_para_testar())
    {
        esteira_andar_milimetros(-(float)distancia_teste_esteira_mm);  // negativo = para trás
        menu.mostrar_aviso("Voltando...");
    }
}
static void acao_esteira_parar()
{
    esteira_parar_com_rampa();
    menu.mostrar_aviso("Parando...");
}

// Saídas PWM avulsas
static int32_t ler_vibracao_1() { return vibracao_potencia_atual(1); }
static void escrever_vibracao_1(int32_t v)
{
    if (livre_para_testar())
    {
        vibracao_definir_potencia(1, (uint8_t)v);
    }
}
static int32_t ler_vibracao_2() { return vibracao_potencia_atual(2); }
static void escrever_vibracao_2(int32_t v)
{
    if (livre_para_testar())
    {
        vibracao_definir_potencia(2, (uint8_t)v);
    }
}
static int32_t ler_motor_cc() { return motor_cc_potencia_atual(); }
static void escrever_motor_cc(int32_t v)
{
    if (livre_para_testar())
    {
        motor_cc_definir_potencia((uint8_t)v);
    }
}

// Pergunta no I2C se tem alguém naquele endereço (0 = respondeu)
static bool endereco_responde(uint8_t endereco)
{
    Wire.beginTransmission(endereco);
    return Wire.endTransmission() == 0;
}

// Tela viva: mostra cada placa I2C e se ela está respondendo (atualiza sozinha,
// então dá para mexer nos fios e ver na hora quando a placa aparece)
static int tela_varredura_i2c(int, LinhasDaTela linhas, int)
{
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Display 0x3C: %s", endereco_responde(ENDERECO_I2C_OLED) ? "OK" : "FALTA");
    snprintf(linhas[1], MENU_TAMANHO_TEXTO, "Cor     0x39: %s",
             endereco_responde(ENDERECO_I2C_SENSOR_COR) ? "OK" : "FALTA");
    snprintf(linhas[2], MENU_TAMANHO_TEXTO, "Servos  0x40: %s", endereco_responde(ENDERECO_I2C_SERVOS) ? "OK" : "FALTA");
    // Conta qualquer outro endereço que responda (ex.: 0x70 do PCA9685, ou um jumper de endereço mudado)
    int outros_encontrados = 0;
    int primeiro_outro = -1;
    for (uint8_t endereco = 1; endereco < 127; endereco++)
    {
        const bool e_conhecido = endereco == ENDERECO_I2C_OLED || endereco == ENDERECO_I2C_SENSOR_COR ||
                                 endereco == ENDERECO_I2C_SERVOS;
        if (!e_conhecido && endereco_responde(endereco))
        {
            outros_encontrados++;
            if (primeiro_outro < 0)
            {
                primeiro_outro = endereco;
            }
        }
    }
    if (outros_encontrados == 0)
    {
        snprintf(linhas[3], MENU_TAMANHO_TEXTO, "Outros: nenhum");
    }
    else
    {
        snprintf(linhas[3], MENU_TAMANHO_TEXTO, "Outros: %d (0x%02X)", outros_encontrados & 0x7F,
                 primeiro_outro & 0x7F);
    }
    snprintf(linhas[4], MENU_TAMANHO_TEXTO, "0x70 = PCA tambem");
    return 5;
}

static void acao_parar_tudo()
{
    maquina_parar_tudo();
    motor_esteira_energizado = 0;
    menu.mostrar_aviso("Tudo parado");
}

// ---------------------------------------------------------------------
//  3.7) WI-FI E RELATÓRIO
// ---------------------------------------------------------------------
static int32_t ler_wifi_ligado()            { return rede_wifi_do_esp_ligado() ? 1 : 0; }
static void escrever_wifi_ligado(int32_t v) { rede_ligar_wifi_do_esp(v != 0); }

static int tela_como_conectar(int, LinhasDaTela linhas, int)
{
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Rede: %s", WIFI_DO_ESP_NOME);
    snprintf(linhas[1], MENU_TAMANHO_TEXTO, "Senha: %s", WIFI_DO_ESP_SENHA);
    snprintf(linhas[2], MENU_TAMANHO_TEXTO, "Abra 192.168.4.1");
    snprintf(linhas[3], MENU_TAMANHO_TEXTO, "Conectados: %d", rede_aparelhos_conectados());
    snprintf(linhas[4], MENU_TAMANHO_TEXTO, "Wi-Fi %s", rede_wifi_do_esp_ligado() ? "ligado" : "DESLIGADO");
    return 5;
}

static void acao_enviar_relatorio()
{
    if (relatorio_nuvem_enviar_sessao())
    {
        menu.mostrar_aviso("Enviando relatorio");
    }
    else
    {
        menu.mostrar_aviso(relatorio_nuvem_situacao(), 3000);  // mostra o motivo
    }
}

static int tela_situacao_do_envio(int, LinhasDaTela linhas, int)
{
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Envio do relatorio:");
    snprintf(linhas[1], MENU_TAMANHO_TEXTO, "%s", relatorio_nuvem_situacao());
    snprintf(linhas[2], MENU_TAMANHO_TEXTO, "Para: %.15s", rede_email_escolhido()[0] ? rede_email_escolhido() : "(nenhum)");
    snprintf(linhas[3], MENU_TAMANHO_TEXTO, "Wi-Fi: %.14s",
             rede_wifi_internet_nome()[0] ? rede_wifi_internet_nome() : "(nenhum)");
    return 4;
}

static int tela_email_escolhido(int, LinhasDaTela linhas, int)
{
    const char* email = rede_email_escolhido();
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "E-mail do relatorio:");
    if (email[0] == '\0')
    {
        snprintf(linhas[1], MENU_TAMANHO_TEXTO, "(nenhum escolhido)");
        snprintf(linhas[2], MENU_TAMANHO_TEXTO, "Conecte no Wi-Fi do");
        snprintf(linhas[3], MENU_TAMANHO_TEXTO, "ESP para escolher.");
        return 4;
    }
    // O e-mail pode ser maior que a tela: quebra em pedaços de 21 letras
    const int letras_por_linha = 21;
    const int tamanho_email = (int)strlen(email);
    int linha = 1;
    for (int inicio = 0; inicio < tamanho_email && linha < 5; inicio += letras_por_linha, linha++)
    {
        snprintf(linhas[linha], MENU_TAMANHO_TEXTO, "%.21s", email + inicio);
    }
    return linha;
}

// Trocar o e-mail pelo OLED: gira para ver os e-mails salvos na página, clique escolhe.
// (Para CADASTRAR um e-mail novo é preciso a página: digitar no encoder seria lento demais.)
static int email_mostrado_na_tela = 0;

static int tela_trocar_email(int evento, LinhasDaTela linhas, int)
{
    const int quantidade = rede_quantidade_emails_salvos();
    if (quantidade == 0)
    {
        snprintf(linhas[0], MENU_TAMANHO_TEXTO, "Nenhum e-mail salvo.");
        snprintf(linhas[1], MENU_TAMANHO_TEXTO, "Cadastre na pagina");
        snprintf(linhas[2], MENU_TAMANHO_TEXTO, "192.168.4.1");
        return 3;
    }
    if (evento == EVENTO_ENTRAR)
    {
        // Começa mostrando o e-mail que já está escolhido
        email_mostrado_na_tela = rede_indice_email_escolhido() >= 0 ? rede_indice_email_escolhido() : 0;
    }
    else if (evento == EVENTO_DIREITA)
    {
        email_mostrado_na_tela = (email_mostrado_na_tela + 1) % quantidade;  // depois do último volta ao 1º
    }
    else if (evento == EVENTO_ESQUERDA)
    {
        email_mostrado_na_tela = (email_mostrado_na_tela + quantidade - 1) % quantidade;
    }
    else if (evento == EVENTO_CLIQUE)
    {
        rede_escolher_email_da_lista(email_mostrado_na_tela);
        menu.mostrar_aviso("E-mail escolhido!");
    }
    if (email_mostrado_na_tela >= quantidade)
    {
        email_mostrado_na_tela = 0;  // um e-mail foi apagado na página enquanto a tela estava aberta
    }

    const bool e_o_escolhido = (email_mostrado_na_tela == rede_indice_email_escolhido());
    snprintf(linhas[0], MENU_TAMANHO_TEXTO, "E-mail %d de %d %s", (email_mostrado_na_tela + 1) % 10,
             quantidade % 10, e_o_escolhido ? "[ATUAL]" : "");  // "% 10": a lista tem no máximo 5
    // O e-mail pode ser maior que a tela: quebra em pedaços de 21 letras (até 3 linhas)
    const char* email = rede_email_da_lista(email_mostrado_na_tela);
    const int tamanho_email = (int)strlen(email);
    int linha = 1;
    for (int inicio = 0; inicio < tamanho_email && linha < 4; inicio += 21, linha++)
    {
        snprintf(linhas[linha], MENU_TAMANHO_TEXTO, "%.21s", email + inicio);
    }
    snprintf(linhas[linha], MENU_TAMANHO_TEXTO, "%s", e_o_escolhido ? "(ja e o escolhido)" : "Clique p/ escolher");
    return linha + 1;
}

// =====================================================================
//  4) A ÁRVORE DO MENU
//  Cada lista abaixo é uma "tela" do menu. Um item_submenu abre outra lista.
//  Para entender o menu, comece pelo MENU_PRINCIPAL (no fim) e vá subindo.
// =====================================================================


static const Item MENU_SEPARAR[] = {
    item_acao("Iniciar", acao_iniciar_separacao),
    item_acao("Parar", acao_parar_separacao),
    item_vivo("Painel ao vivo", tela_painel_ao_vivo),
};

static const Item MENU_RESULTADOS[] = {
    item_vivo("Contagem", tela_contagem),
    item_vivo("Ultima tampa", tela_ultima_tampa),
    item_acao("Relatorio no Serial", acao_relatorio_no_serial),
    item_acao("Zerar contagem", acao_zerar_contagem),
};

// Nomes para os itens de escolha
static const char* const NOMES_NAO_SIM[] = {"nao", "sim"};
static const char* const* const NOMES_DAS_CORES = NOME_DO_DESTINO + 1;  // pula o "Metal": começa em "Branca"

// Calibrar cores: escolha a cor no 1º item e use os outros
static const Item MENU_CALIBRAR[] = {
    item_escolha("Cor", ler_cor_escolhida, escrever_cor_escolhida, NOMES_DAS_CORES, QUANTIDADE_CORES),
    item_tela("Calibrar 8 tampas", tela_calibrar_cor),
    item_tela("Testar leitura", tela_testar_leitura),
    item_vivo("Situacao", tela_situacao_das_cores),
    item_acao("Apagar esta cor", acao_apagar_cor_escolhida),
};

// Ajustes > Servos e desvios: escolha o destino no 1º item e ajuste o desviador dele
static const Item MENU_DESVIADORES[] = {
    item_escolha("Destino", ler_destino_em_edicao, escrever_destino_em_edicao, NOME_DO_DESTINO,
                 QUANTIDADE_DESVIADORES),
    item_valor("Servo canal", ler_canal_servo, escrever_canal_servo, 0, QUANTIDADE_CANAIS_SERVO - 1, 1),
    item_valor("Distancia mm", ler_distancia_desviador, escrever_distancia_desviador, 0, 3000, 5),
    item_valor("Fechado us", ler_pulso_fechado, escrever_pulso_fechado, SERVO_PULSO_MINIMO_US, SERVO_PULSO_MAXIMO_US, 10),
    item_valor("Aberto us", ler_pulso_aberto, escrever_pulso_aberto, SERVO_PULSO_MINIMO_US, SERVO_PULSO_MAXIMO_US, 10),
    item_acao("Testar desvio", acao_testar_desviador),
    item_acao("Salvar ajustes", acao_salvar_ajustes),
};

// Ajustes > Sensores IR: escolha qual conector é a entrada e qual é a saída
static const char* const NOMES_IR_ENTRADA[] = {"IR1", "IR2", "IR3", "IR4"};
static const char* const NOMES_IR_SAIDA[] = {"nao usa", "IR1", "IR2", "IR3", "IR4"};
static const Item MENU_SENSORES_IR[] = {
    item_escolha("IR entrada", ler_ir_entrada, escrever_ir_entrada, NOMES_IR_ENTRADA, QUANTIDADE_SENSORES_IR),
    item_valor("IR>leitor mm", ler_distancia_ir_entrada, escrever_distancia_ir_entrada, 0, 300, 1),
    item_escolha("IR saida", ler_ir_saida, escrever_ir_saida, NOMES_IR_SAIDA, QUANTIDADE_SENSORES_IR + 1),
    item_vivo("Ver sensores", tela_sensores_ir),
    item_acao("Salvar ajustes", acao_salvar_ajustes),
};

// Ajustes > Rolo da esteira. O raio aparece com uma casa decimal (175 -> "17.5")
static const Item MENU_ROLO_DA_ESTEIRA[] = {
    item_valor("Raio do rolo mm", ler_raio_rolo, escrever_raio_rolo, RAIO_ROLO_MINIMO_DECIMOS_MM,
               RAIO_ROLO_MAXIMO_DECIMOS_MM, 1, 1),
    item_acao("Girar 1 volta", acao_girar_uma_volta),
    item_tela("Calibrar c/ regua", tela_calibrar_rolo_com_regua),
    item_vivo("Ver contas", tela_informacoes_rolo),
    item_acao("Salvar ajustes", acao_salvar_ajustes),
};

static const Item MENU_AJUSTES[] = {
    item_valor("Limiar T x10", ler_limiar_T, escrever_limiar_T, 10, 300, 5),
    item_valor("Velocidade mm/s", ler_velocidade, escrever_velocidade, 5, 200, 5),
    item_valor("Vibracao %", ler_vibracao, escrever_vibracao, 0, 100, 5),
    item_submenu("Sensores IR", MENU_SENSORES_IR),
    item_valor("Fim esteira mm", ler_leitor_ate_fim, escrever_leitor_ate_fim, 50, 3000, 10),
    item_submenu("Rolo da esteira", MENU_ROLO_DA_ESTEIRA),
    item_submenu("Servos e desvios", MENU_DESVIADORES),
    item_acao("Salvar ajustes", acao_salvar_ajustes),
    item_acao("Restaurar padrao", acao_restaurar_padrao),
};

static const Item MENU_TESTE_SERVOS[] = {
    item_valor("Canal", ler_canal_servo_teste, escrever_canal_servo_teste, 0, QUANTIDADE_CANAIS_SERVO - 1, 1),
    item_valor("Pulso us", ler_pulso_servo_teste, escrever_pulso_servo_teste, SERVO_PULSO_MINIMO_US,
               SERVO_PULSO_MAXIMO_US, 10),
    item_acao("Centro", acao_servo_no_centro),
    item_acao("Soltar servo", acao_soltar_servo),
};

static const Item MENU_TESTE_ESTEIRA[] = {
    item_escolha("Energizar", ler_motor_energizado, escrever_motor_energizado, NOMES_NAO_SIM, 2),
    item_valor("Distancia mm", ler_distancia_teste, escrever_distancia_teste, 5, 500, 5),
    item_acao("Andar", acao_esteira_andar),
    item_acao("Voltar", acao_esteira_voltar),
    item_acao("Parar", acao_esteira_parar),
};

static const Item MENU_TESTE_PWM[] = {
    item_valor("Vibracao 1 %", ler_vibracao_1, escrever_vibracao_1, 0, 100, 5),
    item_valor("Vibracao 2 %", ler_vibracao_2, escrever_vibracao_2, 0, 100, 5),
    item_valor("Motor CC %", ler_motor_cc, escrever_motor_cc, 0, 100, 5),
};

static const Item MENU_TESTES[] = {
    item_vivo("Entradas", tela_entradas),
    item_vivo("AS7341 ao vivo", tela_sensor_cor_ao_vivo),
    item_escolha("LED", ler_led, escrever_led, NOMES_NAO_SIM, 2),
    item_valor("Ganho AS7341", ler_ganho, escrever_ganho, 0, 10, 1),
    item_submenu("Servos", MENU_TESTE_SERVOS),
    item_submenu("Esteira", MENU_TESTE_ESTEIRA),
    item_submenu("Saidas PWM", MENU_TESTE_PWM),
    item_vivo("Varredura I2C", tela_varredura_i2c),
    item_acao("Parar tudo", acao_parar_tudo),
};

static const Item MENU_WIFI[] = {
    item_escolha("Wi-Fi ligado", ler_wifi_ligado, escrever_wifi_ligado, NOMES_NAO_SIM, 2),
    item_vivo("Como conectar", tela_como_conectar),
    item_vivo("E-mail escolhido", tela_email_escolhido),
    item_tela("Trocar e-mail", tela_trocar_email),
    item_acao("Enviar relatorio", acao_enviar_relatorio),
    item_vivo("Situacao do envio", tela_situacao_do_envio),
};

static const Item MENU_PRINCIPAL[] = {
    item_submenu("Separar", MENU_SEPARAR),         item_submenu("Resultados", MENU_RESULTADOS),
    item_submenu("Calibrar cores", MENU_CALIBRAR), item_submenu("Ajustes", MENU_AJUSTES),
    item_submenu("Testes", MENU_TESTES),           item_submenu("Wi-Fi e e-mail", MENU_WIFI),
};

// =====================================================================
//  5) INÍCIO E LOOP
// =====================================================================
static bool emergencia_na_volta_anterior = false;

void interface_iniciar()
{
    encoder_iniciar();
    Tela* tela_escolhida = &tela_serial;  // se o OLED não responder, usa o Serial
    // true = reinicia o display; false = não inicia o Wire de novo (o main já fez isso)
    if (display_oled.begin(SSD1306_SWITCHCAPVCC, ENDERECO_I2C_OLED, true, false))
    {
        tela_escolhida = &tela_oled;
        // Brilho no máximo (0 a 255; a biblioteca começa em 207): ajuda a ler a faixa amarela
        display_oled.ssd1306_command(SSD1306_SETCONTRAST);
        display_oled.ssd1306_command(255);
    }
    else
    {
        Serial.println("AVISO: OLED nao respondeu em 0x3C: o menu vai aparecer no Serial.");
    }
    menu.iniciar(MENU_PRINCIPAL, sizeof(MENU_PRINCIPAL) / sizeof(MENU_PRINCIPAL[0]), "SEPARADORA TCC",
                 tela_escolhida);
}

void interface_loop()
{
    // Emergência: avisa na tela e ignora o encoder até ser liberada
    const bool emergencia_agora = maquina_em_emergencia();
    if (emergencia_agora != emergencia_na_volta_anterior)
    {
        emergencia_na_volta_anterior = emergencia_agora;
        if (emergencia_agora)
        {
            motor_esteira_energizado = 0;
            menu.mostrar_aviso("EMERGENCIA!", 3600000UL);  // fica até liberar (1 hora no máximo)
        }
        else
        {
            menu.mostrar_aviso("Emergencia liberada", 2000);
        }
    }

    const int evento = encoder_proximo_evento();
    if (evento != EVENTO_NADA && !emergencia_agora)
    {
        menu.tratar_evento(evento);
    }
    menu.atualizar(millis());
}
