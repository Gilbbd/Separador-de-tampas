// =====================================================================
//  ui_logica.cpp - quadratura, botão e motor de menu (veja ui_logica.h)
// =====================================================================
#include "ui_logica.h"
#include <stdio.h>
#include <string.h>

namespace ui
{

// =====================================================================
//  1) QUADRATURA
// =====================================================================

// Tabela das 16 transições possíveis. Índice = (estado_antigo << 2) | estado_novo.
// Sequência "para frente": 00 -> 01 -> 11 -> 10 -> 00 (cada passo vale +1).
// Pular dois estados de uma vez (00 <-> 11 ou 01 <-> 10) é impossível num
// encoder bom: é ruído, e vale 0.
static const int8_t TABELA[16] = {
    /* antigo 00 */ 0,  +1, -1, 0,
    /* antigo 01 */ -1, 0,  0,  +1,
    /* antigo 10 */ +1, 0,  0,  -1,
    /* antigo 11 */ 0,  -1, +1, 0,
};

int8_t quad_passo(uint8_t estado_antigo, uint8_t estado_novo)
{
    return TABELA[((estado_antigo & 3) << 2) | (estado_novo & 3)];
}

void quad_iniciar(Quadratura& q, uint8_t estado_inicial, int transicoes_por_clique, bool inverter)
{
    q.estado = estado_inicial & 3;
    q.acumulado = 0;
    q.transicoes_por_clique = (int8_t)(transicoes_por_clique < 1 ? 1 : transicoes_por_clique);
    q.inverter = inverter;
}

int8_t quad_atualizar(Quadratura& q, uint8_t novo_estado)
{
    novo_estado &= 3;
    if (novo_estado == q.estado)
    {
        return 0;  // nada mudou
    }
    const int8_t passo = quad_passo(q.estado, novo_estado);
    q.estado = novo_estado;
    if (passo == 0)
    {
        q.acumulado = 0;  // salto inválido: é ruído, recomeça a contagem
        return 0;
    }

    // Soma as transições; só completa um clique quando chegar a +4 ou -4
    q.acumulado = (int8_t)(q.acumulado + passo);
    if (q.acumulado >= q.transicoes_por_clique)
    {
        q.acumulado = 0;
        return q.inverter ? -1 : +1;
    }
    if (q.acumulado <= -q.transicoes_por_clique)
    {
        q.acumulado = 0;
        return q.inverter ? +1 : -1;
    }
    return 0;
}

// =====================================================================
//  2) BOTÃO
// =====================================================================
void botao_iniciar(Botao& b, uint16_t ms_debounce, uint16_t ms_longo)
{
    b.estavel = false;
    b.lido = false;
    b.t_mudanca = 0;
    b.t_pressionado = 0;
    b.longo_enviado = false;
    b.ms_debounce = ms_debounce;
    b.ms_longo = ms_longo;
}

int botao_atualizar(Botao& b, bool pressionado, uint32_t agora_ms)
{
    // 1) Debounce: a leitura só vale depois de ficar igual por ms_debounce.
    //    (o contato do botão "trepida" por alguns milissegundos ao apertar e soltar)
    if (pressionado != b.lido)
    {
        b.lido = pressionado;
        b.t_mudanca = agora_ms;
    }
    if (b.lido != b.estavel && (agora_ms - b.t_mudanca) >= b.ms_debounce)
    {
        b.estavel = b.lido;
        if (b.estavel)
        {
            // Acabou de ser apertado: começa a contar o tempo para o clique longo
            b.t_pressionado = agora_ms;
            b.longo_enviado = false;
            return BTN_NADA;
        }
        // Acabou de ser solto: é um clique curto, a não ser que o longo já tenha saído
        return b.longo_enviado ? BTN_NADA : BTN_CLIQUE;
    }

    // 2) Clique longo: avisa uma vez, enquanto o botão ainda está apertado
    if (b.estavel && !b.longo_enviado && (agora_ms - b.t_pressionado) >= b.ms_longo)
    {
        b.longo_enviado = true;
        return BTN_LONGO;
    }
    return BTN_NADA;
}

// =====================================================================
//  3) MENU
// =====================================================================
static const uint32_t PERIODO_VIVO_MS = 250;  // de quanto em quanto tempo uma tela viva se atualiza

// Quebra de linha "palavra por palavra" (usada para o nome grande no carrossel).
// Para cada linha: anda letra por letra até a largura e lembra onde terminou a
// última palavra inteira; corta ali. Se nenhuma palavra coube, corta no limite.
int quebrar_texto(const char* texto, int largura, char saida[][MENU_TEXTO_MAX], int max_linhas)
{
    if (largura > MENU_TEXTO_MAX - 1)
    {
        largura = MENU_TEXTO_MAX - 1;
    }
    if (texto == nullptr || largura < 1)
    {
        return 0;
    }
    int n = 0;
    const char* p = texto;
    while (n < max_linhas)
    {
        while (*p == ' ')
        {
            p++;  // a linha nunca começa com espaço
        }
        if (*p == '\0')
        {
            break;
        }
        int corte = 0;  // quantas letras vão para esta linha
        int i = 0;
        while (i < largura && p[i] != '\0')
        {
            i++;
            if (p[i] == ' ' || p[i] == '\0')
            {
                corte = i;  // uma palavra terminou aqui e ainda cabe
            }
        }
        if (corte == 0)
        {
            corte = i;  // palavra maior que a linha: parte no limite
        }
        memcpy(saida[n], p, (size_t)corte);
        saida[n][corte] = '\0';
        n++;
        p += corte;
    }
    return n;
}

void Menu::iniciar(const Item* raiz, int n_raiz, const char* titulo_raiz, Tela* tela)
{
    tela_ = tela;
    nivel_ = 0;
    pilha_[0].itens = raiz;
    pilha_[0].n = n_raiz;
    pilha_[0].sel = 0;
    pilha_[0].titulo = titulo_raiz;
    editando_ = false;
    vivo_ = nullptr;
    vivo_n_ = 0;
    tem_aviso_ = false;
    agora_ = 0;
    redesenhar();
}

// Gira o carrossel 'delta' itens (depois do último vem o primeiro, e vice-versa)
void Menu::mover(int delta)
{
    Nivel& n = pilha_[nivel_];
    if (n.n <= 0)
    {
        return;
    }
    n.sel = (n.sel + delta + n.n) % n.n;
}

// Chama a função da tela aberta com um evento e guarda as linhas que ela montou
void Menu::chamar_tela(int ev)
{
    if (vivo_ == nullptr || vivo_->tela == nullptr)
    {
        vivo_n_ = 0;
        return;
    }
    int n = vivo_->tela(ev, vivo_linhas_, MENU_LINHAS_VISIVEIS);
    if (n < 0)
    {
        n = 0;
    }
    if (n > MENU_LINHAS_VISIVEIS)
    {
        n = MENU_LINHAS_VISIVEIS;
    }
    vivo_n_ = n;
}

void Menu::abrir_tela(const Item* it)
{
    vivo_ = it;
    t_vivo_ = agora_;
    chamar_tela(EV_ENTRAR);  // a tela fica sabendo que abriu (ex.: zera a calibração)
}

void Menu::evento(int ev)
{
    if (ev == EV_NADA)
    {
        return;
    }

    // --- Tela viva ou interativa aberta ---
    if (vivo_ != nullptr)
    {
        const bool interativa = (vivo_->tipo == ITEM_TELA);
        const bool sair = (ev == EV_LONGO) || (!interativa && ev == EV_CLIQUE);
        if (sair)
        {
            chamar_tela(EV_SAIR);  // a tela pode desligar o que ligou (ex.: LED)
            vivo_ = nullptr;
        }
        else if (interativa)
        {
            chamar_tela(ev);  // giro e clique vão para a tela
        }
        else
        {
            return;  // tela viva: girar não faz nada
        }
        redesenhar();
        return;
    }

    Nivel& n = pilha_[nivel_];
    if (n.n <= 0)
    {
        // Lista vazia: só dá para voltar
        if (ev == EV_LONGO && nivel_ > 0)
        {
            nivel_--;
            redesenhar();
        }
        return;
    }
    const Item& it = n.itens[n.sel];

    // --- Editando um valor: girar muda, clique confirma ---
    if (editando_)
    {
        if (ev == EV_ESQ || ev == EV_DIR)
        {
            int32_t v = it.ler ? it.ler() : 0;
            v += (ev == EV_DIR) ? it.passo : -it.passo;
            if (v < it.min)
            {
                v = it.min;
            }
            if (v > it.max)
            {
                v = it.max;
            }
            if (it.escrever)
            {
                it.escrever(v);
            }
        }
        else
        {
            editando_ = false;  // clique ou clique longo: termina a edição
        }
        redesenhar();
        return;
    }

    // --- Navegando na lista ---
    switch (ev)
    {
        case EV_ESQ:
            mover(-1);
            break;
        case EV_DIR:
            mover(+1);
            break;
        case EV_LONGO:
            if (nivel_ > 0)
            {
                nivel_--;  // volta um nível
            }
            break;
        case EV_CLIQUE:
            if (it.tipo == ITEM_SUBMENU)
            {
                if (nivel_ + 1 < MENU_PROFUNDIDADE_MAX && it.filhos != nullptr)
                {
                    nivel_++;
                    pilha_[nivel_].itens = it.filhos;
                    pilha_[nivel_].n = it.n_filhos;
                    pilha_[nivel_].sel = 0;
                    pilha_[nivel_].titulo = it.titulo;
                }
            }
            else if (it.tipo == ITEM_ACAO)
            {
                if (it.acao)
                {
                    it.acao();
                }
            }
            else if (it.tipo == ITEM_VALOR)
            {
                editando_ = (it.ler != nullptr && it.escrever != nullptr);
            }
            else if (it.tipo == ITEM_VIVO || it.tipo == ITEM_TELA)
            {
                abrir_tela(&it);
            }
            break;
        default:
            break;
    }
    redesenhar();
}

void Menu::atualizar(uint32_t agora_ms)
{
    agora_ = agora_ms;
    if (vivo_ != nullptr)
    {
        // Tela aberta: pede linhas novas de tempos em tempos
        if (agora_ - t_vivo_ >= PERIODO_VIVO_MS)
        {
            t_vivo_ = agora_;
            chamar_tela(EV_NADA);
            redesenhar();
        }
        return;
    }
    if (tem_aviso_ && (int32_t)(agora_ - t_aviso_fim_) >= 0)
    {
        tem_aviso_ = false;  // o aviso venceu: volta o rodapé normal
        redesenhar();
    }
}

void Menu::aviso(const char* texto, uint32_t duracao_ms)
{
    snprintf(aviso_, sizeof(aviso_), "%s", texto);
    tem_aviso_ = true;
    t_aviso_fim_ = agora_ + duracao_ms;
    redesenhar();
}

void Menu::redesenhar()
{
    if (tela_ == nullptr)
    {
        return;
    }
    // --- Tela viva ou interativa: desenha as linhas que a própria tela montou ---
    if (vivo_ != nullptr)
    {
        const char* ponteiros[MENU_LINHAS_VISIVEIS];
        for (int i = 0; i < vivo_n_; i++)
        {
            ponteiros[i] = vivo_linhas_[i];
        }
        const char* rodape = (vivo_->tipo == ITEM_TELA) ? "clique:ok segure:sai" : "clique: sair";
        if (tem_aviso_ && (int32_t)(agora_ - t_aviso_fim_) < 0)
        {
            rodape = aviso_;
        }
        tela_->desenhar_linhas(vivo_->titulo, ponteiros, vivo_n_, rodape);
        return;
    }

    // --- Carrossel: só o item da vez ---
    const Nivel& n = pilha_[nivel_];
    if (n.n <= 0)
    {
        tela_->desenhar_linhas(n.titulo, nullptr, 0, "segure: volta");
        return;
    }
    const Item& it = n.itens[n.sel];
    char valor[MENU_TEXTO_MAX];
    const char* p_valor = nullptr;  // só itens VALOR mostram um número
    if (it.tipo == ITEM_VALOR)
    {
        snprintf(valor, sizeof(valor), "%ld", it.ler ? (long)it.ler() : 0L);
        p_valor = valor;
    }
    // Rodapé = o que o botão faz agora ("seg" = segure o botão). Cabe em 21 letras.
    const char* rodape;
    if (editando_)
    {
        rodape = "gire:muda clique:ok";
    }
    else if (tem_aviso_)
    {
        rodape = aviso_;
    }
    else if (it.tipo == ITEM_SUBMENU)
    {
        rodape = (nivel_ > 0) ? "clique:abre seg:volta" : "clique: abrir";
    }
    else
    {
        rodape = (nivel_ > 0) ? "clique:ok seg:volta" : "clique: ok";
    }
    tela_->desenhar_item(n.titulo, n.sel + 1, n.n, it.titulo, p_valor, editando_, rodape);
}

}  // namespace ui
