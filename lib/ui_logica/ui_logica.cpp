// =====================================================================
//  ui_logica.cpp - encoder, botão e menu (explicação no ui_logica.h)
// =====================================================================
#include "ui_logica.h"
#include <stdio.h>
#include <string.h>

namespace ui
{

// =====================================================================
//  1) QUADRATURA DO ENCODER
// =====================================================================

// Tabela com as 16 mudanças possíveis. Índice = (estado_antigo << 2) | estado_novo.
// +1 = um passo para a direita, -1 = para a esquerda, 0 = sem mudança ou
// pulo impossível (00 <-> 11 ou 01 <-> 10), que só acontece com ruído.
static const int8_t TABELA_TRANSICOES[16] = {
    /* antigo 00 */ 0,  +1, -1, 0,
    /* antigo 01 */ -1, 0,  0,  +1,
    /* antigo 10 */ +1, 0,  0,  -1,
    /* antigo 11 */ 0,  -1, +1, 0,
};

void encoder_decodificador_iniciar(DecodificadorEncoder& decodificador, uint8_t estado_inicial,
                                   int transicoes_por_clique, bool inverter_sentido)
{
    decodificador.estado_anterior = estado_inicial & 3;  // "& 3" fica só com os 2 bits (CLK e DT)
    decodificador.transicoes_acumuladas = 0;
    decodificador.transicoes_por_clique = (int8_t)(transicoes_por_clique < 1 ? 1 : transicoes_por_clique);
    decodificador.inverter_sentido = inverter_sentido;
}

int8_t encoder_decodificador_atualizar(DecodificadorEncoder& decodificador, uint8_t estado_novo)
{
    estado_novo &= 3;
    if (estado_novo == decodificador.estado_anterior)
    {
        return 0;  // nada mudou
    }
    // Consulta a tabela: esta mudança foi um passo para que lado?
    const int8_t passo = TABELA_TRANSICOES[(decodificador.estado_anterior << 2) | estado_novo];
    decodificador.estado_anterior = estado_novo;
    if (passo == 0)
    {
        decodificador.transicoes_acumuladas = 0;  // pulo inválido = ruído: recomeça a contagem
        return 0;
    }

    // Soma os passos; só vira um clique quando chegar a +4 ou -4
    decodificador.transicoes_acumuladas = (int8_t)(decodificador.transicoes_acumuladas + passo);
    if (decodificador.transicoes_acumuladas >= decodificador.transicoes_por_clique)
    {
        decodificador.transicoes_acumuladas = 0;
        return decodificador.inverter_sentido ? -1 : +1;  // um clique para a direita
    }
    if (decodificador.transicoes_acumuladas <= -decodificador.transicoes_por_clique)
    {
        decodificador.transicoes_acumuladas = 0;
        return decodificador.inverter_sentido ? +1 : -1;  // um clique para a esquerda
    }
    return 0;  // ainda no meio de um clique
}

// =====================================================================
//  2) BOTÃO
// =====================================================================
void botao_iniciar(EstadoBotao& botao, uint16_t tempo_antirrepique_ms, uint16_t tempo_clique_longo_ms)
{
    botao.apertado_confirmado = false;
    botao.ultima_leitura = false;
    botao.momento_ultima_mudanca_ms = 0;
    botao.momento_que_apertou_ms = 0;
    botao.clique_longo_ja_avisado = false;
    botao.tempo_antirrepique_ms = tempo_antirrepique_ms;
    botao.tempo_clique_longo_ms = tempo_clique_longo_ms;
}

int botao_atualizar(EstadoBotao& botao, bool esta_apertado, uint32_t agora_ms)
{
    // 1) Antirrepique: o contato "trepida" alguns milissegundos ao apertar e soltar.
    //    A leitura só vale depois de ficar igual por tempo_antirrepique_ms.
    if (esta_apertado != botao.ultima_leitura)
    {
        botao.ultima_leitura = esta_apertado;     // mudou: anota a leitura
        botao.momento_ultima_mudanca_ms = agora_ms;  // e quando mudou
    }
    const bool leitura_estavel = (agora_ms - botao.momento_ultima_mudanca_ms) >= botao.tempo_antirrepique_ms;
    if (botao.ultima_leitura != botao.apertado_confirmado && leitura_estavel)
    {
        botao.apertado_confirmado = botao.ultima_leitura;
        if (botao.apertado_confirmado)
        {
            // Acabou de apertar: começa a contar o tempo para o clique longo
            botao.momento_que_apertou_ms = agora_ms;
            botao.clique_longo_ja_avisado = false;
            return BOTAO_NADA;
        }
        // Acabou de soltar: é clique curto, a não ser que o longo já tenha sido avisado
        return botao.clique_longo_ja_avisado ? BOTAO_NADA : BOTAO_CLIQUE_CURTO;
    }

    // 2) Clique longo: avisa uma vez, com o botão ainda apertado
    const bool segurou_tempo_suficiente =
        (agora_ms - botao.momento_que_apertou_ms) >= botao.tempo_clique_longo_ms;
    if (botao.apertado_confirmado && !botao.clique_longo_ja_avisado && segurou_tempo_suficiente)
    {
        botao.clique_longo_ja_avisado = true;
        return BOTAO_CLIQUE_LONGO;
    }
    return BOTAO_NADA;
}

// =====================================================================
//  3) MENU
// =====================================================================
static const uint32_t INTERVALO_ATUALIZAR_TELA_VIVA_MS = 250;  // tela viva redesenha 4 vezes por segundo

int quebrar_texto_em_linhas(const char* texto, int largura, char saida[][MENU_TAMANHO_TEXTO], int maximo_linhas)
{
    if (largura > MENU_TAMANHO_TEXTO - 1)
    {
        largura = MENU_TAMANHO_TEXTO - 1;
    }
    if (texto == nullptr || largura < 1)
    {
        return 0;
    }
    int linhas_usadas = 0;
    const char* posicao = texto;  // onde começa a próxima linha
    while (linhas_usadas < maximo_linhas)
    {
        while (*posicao == ' ')
        {
            posicao++;  // uma linha nunca começa com espaço
        }
        if (*posicao == '\0')
        {
            break;  // acabou o texto
        }
        // Anda letra por letra até a largura e lembra onde terminou a última palavra inteira
        int letras_nesta_linha = 0;
        int letra = 0;
        while (letra < largura && posicao[letra] != '\0')
        {
            letra++;
            if (posicao[letra] == ' ' || posicao[letra] == '\0')
            {
                letras_nesta_linha = letra;  // uma palavra acaba aqui e ainda cabe
            }
        }
        if (letras_nesta_linha == 0)
        {
            letras_nesta_linha = letra;  // palavra maior que a linha: corta no limite
        }
        memcpy(saida[linhas_usadas], posicao, (size_t)letras_nesta_linha);
        saida[linhas_usadas][letras_nesta_linha] = '\0';
        linhas_usadas++;
        posicao += letras_nesta_linha;
    }
    return linhas_usadas;
}

void Menu::iniciar(const Item* itens_raiz, int quantidade_itens_raiz, const char* titulo_raiz, Tela* tela)
{
    tela_ = tela;
    nivel_atual_ = 0;
    pilha_niveis_[0].itens = itens_raiz;
    pilha_niveis_[0].quantidade_itens = quantidade_itens_raiz;
    pilha_niveis_[0].item_selecionado = 0;
    pilha_niveis_[0].titulo = titulo_raiz;
    editando_valor_ = false;
    tela_aberta_ = nullptr;
    quantidade_linhas_da_tela_ = 0;
    tem_aviso_ = false;
    redesenhar();
}

// Anda no carrossel; depois do último item volta para o primeiro (e vice-versa)
void Menu::girar_carrossel(int quantidade)
{
    NivelAberto& nivel = pilha_niveis_[nivel_atual_];
    if (nivel.quantidade_itens <= 0)
    {
        return;
    }
    nivel.item_selecionado =
        (nivel.item_selecionado + quantidade + nivel.quantidade_itens) % nivel.quantidade_itens;
}

// Chama a função da tela aberta e guarda as linhas que ela escreveu
void Menu::chamar_funcao_da_tela(int evento)
{
    if (tela_aberta_ == nullptr || tela_aberta_->tela == nullptr)
    {
        quantidade_linhas_da_tela_ = 0;
        return;
    }
    int linhas = tela_aberta_->tela(evento, linhas_da_tela_, MENU_LINHAS_POR_TELA);
    if (linhas < 0)
    {
        linhas = 0;
    }
    if (linhas > MENU_LINHAS_POR_TELA)
    {
        linhas = MENU_LINHAS_POR_TELA;
    }
    quantidade_linhas_da_tela_ = linhas;
}

void Menu::abrir_tela(const Item* item)
{
    tela_aberta_ = item;
    momento_ultima_atualizacao_tela_ms_ = agora_ms_;
    chamar_funcao_da_tela(EVENTO_ENTRAR);  // avisa a tela que ela abriu
}

void Menu::tratar_evento(int evento)
{
    if (evento == EVENTO_NADA)
    {
        return;
    }

    // --- Caso 1: há uma tela de texto aberta ---
    if (tela_aberta_ != nullptr)
    {
        const bool e_interativa = (tela_aberta_->tipo == ITEM_TELA);
        // Tela viva sai com clique ou clique longo; tela interativa só com clique longo
        const bool deve_sair = (evento == EVENTO_CLIQUE_LONGO) || (!e_interativa && evento == EVENTO_CLIQUE);
        if (deve_sair)
        {
            chamar_funcao_da_tela(EVENTO_SAIR);  // a tela desliga o que ligou (ex.: LED)
            tela_aberta_ = nullptr;
        }
        else if (e_interativa)
        {
            chamar_funcao_da_tela(evento);  // giro e clique vão para a tela
        }
        else
        {
            return;  // tela viva: girar não faz nada
        }
        redesenhar();
        return;
    }

    NivelAberto& nivel = pilha_niveis_[nivel_atual_];
    if (nivel.quantidade_itens <= 0)
    {
        // Lista vazia: a única coisa possível é voltar
        if (evento == EVENTO_CLIQUE_LONGO && nivel_atual_ > 0)
        {
            nivel_atual_--;
            redesenhar();
        }
        return;
    }
    const Item& item = nivel.itens[nivel.item_selecionado];

    // --- Caso 2: editando um número (girar muda, clique confirma) ---
    if (editando_valor_)
    {
        if (evento == EVENTO_ESQUERDA || evento == EVENTO_DIREITA)
        {
            int32_t valor = item.ler ? item.ler() : 0;
            valor += (evento == EVENTO_DIREITA) ? item.passo : -item.passo;
            // Não deixa passar dos limites
            if (valor < item.minimo)
            {
                valor = item.minimo;
            }
            if (valor > item.maximo)
            {
                valor = item.maximo;
            }
            if (item.escrever)
            {
                item.escrever(valor);
            }
        }
        else
        {
            editando_valor_ = false;  // clique (curto ou longo) termina a edição
        }
        redesenhar();
        return;
    }

    // --- Caso 3: navegando pela lista ---
    switch (evento)
    {
        case EVENTO_ESQUERDA:
            girar_carrossel(-1);
            break;
        case EVENTO_DIREITA:
            girar_carrossel(+1);
            break;
        case EVENTO_CLIQUE_LONGO:
            if (nivel_atual_ > 0)
            {
                nivel_atual_--;  // volta um nível
            }
            break;
        case EVENTO_CLIQUE:
            if (item.tipo == ITEM_SUBMENU)
            {
                // Abre o submenu: empilha um nível novo
                if (nivel_atual_ + 1 < MENU_PROFUNDIDADE_MAXIMA && item.filhos != nullptr)
                {
                    nivel_atual_++;
                    pilha_niveis_[nivel_atual_].itens = item.filhos;
                    pilha_niveis_[nivel_atual_].quantidade_itens = item.quantidade_filhos;
                    pilha_niveis_[nivel_atual_].item_selecionado = 0;
                    pilha_niveis_[nivel_atual_].titulo = item.titulo;
                }
            }
            else if (item.tipo == ITEM_ACAO)
            {
                if (item.acao)
                {
                    item.acao();  // executa a ação
                }
            }
            else if (item.tipo == ITEM_VALOR)
            {
                editando_valor_ = (item.ler != nullptr && item.escrever != nullptr);  // entra na edição
            }
            else if (item.tipo == ITEM_VIVO || item.tipo == ITEM_TELA)
            {
                abrir_tela(&item);
            }
            break;
        default:
            break;
    }
    redesenhar();
}

void Menu::atualizar(uint32_t agora_ms)
{
    agora_ms_ = agora_ms;
    if (tela_aberta_ != nullptr)
    {
        // Tela aberta: pede linhas novas de tempos em tempos (valores ao vivo)
        if (agora_ms_ - momento_ultima_atualizacao_tela_ms_ >= INTERVALO_ATUALIZAR_TELA_VIVA_MS)
        {
            momento_ultima_atualizacao_tela_ms_ = agora_ms_;
            chamar_funcao_da_tela(EVENTO_NADA);
            redesenhar();
        }
        return;
    }
    // O aviso venceu? Volta o rodapé normal.
    if (tem_aviso_ && (int32_t)(agora_ms_ - momento_fim_do_aviso_ms_) >= 0)
    {
        tem_aviso_ = false;
        redesenhar();
    }
}

void Menu::mostrar_aviso(const char* texto, uint32_t duracao_ms)
{
    snprintf(texto_do_aviso_, sizeof(texto_do_aviso_), "%s", texto);
    tem_aviso_ = true;
    momento_fim_do_aviso_ms_ = agora_ms_ + duracao_ms;
    redesenhar();
}

// Escreve um número inteiro com vírgula "imaginária": (175, 1) -> "17.5"
static void formatar_valor(int32_t valor, int casas_decimais, char* saida, int tamanho)
{
    if (casas_decimais <= 0)
    {
        snprintf(saida, tamanho, "%ld", (long)valor);
        return;
    }
    if (casas_decimais > 3)
    {
        casas_decimais = 3;  // mais que 3 casas não cabe bem na tela
    }
    int32_t divisor = 1;
    for (int i = 0; i < casas_decimais; i++)
    {
        divisor *= 10;  // 1 casa -> divide por 10, 2 casas -> por 100
    }
    const char* sinal = (valor < 0) ? "-" : "";
    const int32_t positivo = (valor < 0) ? -valor : valor;
    // Parte depois da vírgula com zeros à esquerda (ex.: 1705 com 2 casas -> "17.05")
    char parte_decimal[8];
    snprintf(parte_decimal, sizeof(parte_decimal), "%03ld", (long)(positivo % divisor));
    const char* digitos_decimais = parte_decimal + (3 - casas_decimais);  // fica só com as casas pedidas
    snprintf(saida, tamanho, "%s%ld.%s", sinal, (long)(positivo / divisor), digitos_decimais);
}

void Menu::redesenhar()
{
    if (tela_ == nullptr)
    {
        return;
    }
    // --- Tela de texto aberta: desenha as linhas que ela montou ---
    if (tela_aberta_ != nullptr)
    {
        const char* ponteiros_linhas[MENU_LINHAS_POR_TELA];
        for (int i = 0; i < quantidade_linhas_da_tela_; i++)
        {
            ponteiros_linhas[i] = linhas_da_tela_[i];
        }
        const char* rodape = (tela_aberta_->tipo == ITEM_TELA) ? "clique:ok segure:sai" : "clique: sair";
        if (tem_aviso_ && (int32_t)(agora_ms_ - momento_fim_do_aviso_ms_) < 0)
        {
            rodape = texto_do_aviso_;
        }
        tela_->desenhar_linhas(tela_aberta_->titulo, ponteiros_linhas, quantidade_linhas_da_tela_, rodape);
        return;
    }

    // --- Carrossel: mostra só o item selecionado ---
    const NivelAberto& nivel = pilha_niveis_[nivel_atual_];
    if (nivel.quantidade_itens <= 0)
    {
        tela_->desenhar_linhas(nivel.titulo, nullptr, 0, "segure: volta");
        return;
    }
    const Item& item = nivel.itens[nivel.item_selecionado];
    char texto_valor[MENU_TAMANHO_TEXTO];
    const char* valor_para_mostrar = nullptr;  // só itens VALOR mostram um número
    if (item.tipo == ITEM_VALOR)
    {
        const int32_t valor = item.ler ? item.ler() : 0;
        const bool tem_nome_para_mostrar = item.nomes != nullptr && valor >= item.minimo && valor <= item.maximo;
        if (tem_nome_para_mostrar)
        {
            snprintf(texto_valor, sizeof(texto_valor), "%s", item.nomes[valor]);  // ex.: "Branca" em vez de 1
        }
        else
        {
            formatar_valor(valor, item.casas_decimais, texto_valor, sizeof(texto_valor));
        }
        valor_para_mostrar = texto_valor;
    }
    // Rodapé: diz o que o botão faz agora ("seg" = segure o botão)
    const char* rodape;
    if (editando_valor_)
    {
        rodape = "gire:muda clique:ok";
    }
    else if (tem_aviso_)
    {
        rodape = texto_do_aviso_;
    }
    else if (item.tipo == ITEM_SUBMENU)
    {
        rodape = (nivel_atual_ > 0) ? "clique:abre seg:volta" : "clique: abrir";
    }
    else
    {
        rodape = (nivel_atual_ > 0) ? "clique:ok seg:volta" : "clique: ok";
    }
    tela_->desenhar_item(nivel.titulo, nivel.item_selecionado + 1, nivel.quantidade_itens, item.titulo,
                         valor_para_mostrar, editando_valor_, rodape);
}

}  // namespace ui
