// =====================================================================
//  ui_logica.h - lógica da interface (C++ puro, sem Arduino)
//  Quadratura do encoder, botão (clique curto e longo) e menu em árvore.
// =====================================================================
#pragma once
#include <stdint.h>

namespace ui
{

// ---------------------------------------------------------------------
//  EVENTOS que a interface entende
//  (o encoder produz ESQ, DIR, CLIQUE e LONGO; ENTRAR e SAIR são avisos
//   que o menu manda para uma tela quando ela abre e quando ela fecha)
// ---------------------------------------------------------------------
enum Evento
{
    EV_NADA = 0,    // nada aconteceu (também usado para "só atualize a tela")
    EV_ESQ = 1,     // girou um clique para a esquerda
    EV_DIR = 2,     // girou um clique para a direita
    EV_CLIQUE = 3,  // apertou e soltou o botão
    EV_LONGO = 4,   // segurou o botão (= voltar)
    EV_ENTRAR = 5,  // a tela acabou de abrir
    EV_SAIR = 6     // a tela vai fechar
};

// =====================================================================
//  1) QUADRATURA: estado = (CLK << 1) | DT, sequência 00-01-11-10.
//  Cada transição vale +1 ou -1; 4 transições = 1 clique do encoder.
// =====================================================================

// Passo de UMA transição: +1, -1 ou 0 (sem mudança ou salto impossível = ruído).
int8_t quad_passo(uint8_t estado_antigo, uint8_t estado_novo);

struct Quadratura
{
    uint8_t estado;                // último estado visto: (CLK << 1) | DT
    int8_t acumulado;              // soma das transições até completar um clique
    int8_t transicoes_por_clique;  // 4 na maioria dos KY-040 (alguns usam 2)
    bool inverter;                 // troca o sentido, se o encoder girar "ao contrário"
};

void quad_iniciar(Quadratura& q, uint8_t estado_inicial, int transicoes_por_clique, bool inverter);

// Chame a cada mudança nos pinos. Devolve +1 ou -1 quando completa UM clique, senão 0.
int8_t quad_atualizar(Quadratura& q, uint8_t novo_estado);

// =====================================================================
//  2) BOTÃO (debounce, clique curto e clique longo)
// =====================================================================
enum EventoBotao
{
    BTN_NADA = 0,
    BTN_CLIQUE = 1,  // apertou e soltou antes do tempo longo (avisa AO SOLTAR)
    BTN_LONGO = 2    // ficou apertado pelo tempo longo (avisa NA HORA, uma vez)
};

struct Botao
{
    bool estavel;            // estado confirmado (true = apertado)
    bool lido;               // última leitura bruta
    uint32_t t_mudanca;      // quando a leitura bruta mudou
    uint32_t t_pressionado;  // quando o botão foi confirmado como apertado
    bool longo_enviado;      // o clique longo já foi avisado nesta pressão
    uint16_t ms_debounce;    // tempo estável para aceitar uma mudança
    uint16_t ms_longo;       // tempo apertado para virar clique longo
};

void botao_iniciar(Botao& b, uint16_t ms_debounce, uint16_t ms_longo);

// Chame sempre que puder, com a leitura atual (true = apertado) e o tempo em ms.
int botao_atualizar(Botao& b, bool pressionado, uint32_t agora_ms);

// =====================================================================
//  3) MENU: árvore de itens (SUBMENU, AÇÃO, VALOR, VIVO, TELA) mostrada
//  como carrossel. Girar = navegar, clique = entrar, segurar = voltar.
// =====================================================================
const int MENU_PROFUNDIDADE_MAX = 4;  // submenus dentro de submenus
const int MENU_LINHAS_VISIVEIS = 5;   // linhas de uma tela viva (fonte pequena, 21 colunas)
const int MENU_TEXTO_MAX = 24;        // tamanho de cada linha de texto (o OLED mostra 21)

// Interface de saída: o menu "desenha" chamando estas funções. Implementações:
// TelaOled e TelaSerial (src/interface.cpp) e TelaFalsa (testes).
class Tela
{
public:
    virtual ~Tela()
    {
    }
    // Carrossel: o item 'pos' (1, 2, ...) de 'total'. 'valor' = nullptr se o item não tem número.
    // 'editando' = true enquanto o giro muda o valor.
    virtual void desenhar_item(const char* titulo, int pos, int total, const char* nome, const char* valor,
                               bool editando, const char* rodape) = 0;
    // Tela viva ou interativa: linhas de texto já montadas pela própria tela.
    virtual void desenhar_linhas(const char* titulo, const char* const* linhas, int n_linhas,
                                 const char* rodape) = 0;
};

// Quebra um texto em linhas de até 'largura' letras, sem cortar palavras
// (uma palavra maior que a linha é partida). Devolve quantas linhas usou.
// Ex.: ("Calibrar cores", 10) -> "Calibrar" / "cores"
int quebrar_texto(const char* texto, int largura, char saida[][MENU_TEXTO_MAX], int max_linhas);

enum TipoItem
{
    ITEM_SUBMENU = 0,
    ITEM_ACAO = 1,
    ITEM_VALOR = 2,
    ITEM_VIVO = 3,
    ITEM_TELA = 4
};

typedef void (*FnAcao)();
typedef int32_t (*FnLer)();
typedef void (*FnEscrever)(int32_t);
// Tela viva/interativa: recebe o evento (EV_NADA = só atualizar), preenche até
// 'max_linhas' linhas de texto e devolve quantas preencheu.
typedef int (*FnTela)(int evento, char linhas[][MENU_TEXTO_MAX], int max_linhas);

struct Item
{
    const char* titulo;
    int tipo;
    const Item* filhos;  // SUBMENU: lista de itens filhos
    int n_filhos;
    FnAcao acao;          // AÇÃO
    FnLer ler;            // VALOR: lê o valor onde ele mora
    FnEscrever escrever;  // VALOR: grava o valor novo
    int32_t min, max, passo;
    FnTela tela;  // VIVO e TELA
};

// Funções para montar os itens de forma legível (veja a árvore em src/interface.cpp)
template <int N> constexpr Item item_submenu(const char* titulo, const Item (&filhos)[N])
{
    return Item{titulo, ITEM_SUBMENU, filhos, N, nullptr, nullptr, nullptr, 0, 0, 0, nullptr};
}
constexpr Item item_acao(const char* titulo, FnAcao acao)
{
    return Item{titulo, ITEM_ACAO, nullptr, 0, acao, nullptr, nullptr, 0, 0, 0, nullptr};
}
constexpr Item item_valor(const char* titulo, FnLer ler, FnEscrever escrever, int32_t minimo, int32_t maximo,
                          int32_t passo)
{
    return Item{titulo, ITEM_VALOR, nullptr, 0, nullptr, ler, escrever, minimo, maximo, passo, nullptr};
}
constexpr Item item_vivo(const char* titulo, FnTela tela)
{
    return Item{titulo, ITEM_VIVO, nullptr, 0, nullptr, nullptr, nullptr, 0, 0, 0, tela};
}
constexpr Item item_tela(const char* titulo, FnTela tela)
{
    return Item{titulo, ITEM_TELA, nullptr, 0, nullptr, nullptr, nullptr, 0, 0, 0, tela};
}

class Menu
{
public:
    void iniciar(const Item* raiz, int n_raiz, const char* titulo_raiz, Tela* tela);

    // Um evento do encoder. Redesenha a tela se algo mudou.
    void evento(int ev);

    // Chamar sempre no loop: atualiza telas vivas e apaga avisos vencidos.
    void atualizar(uint32_t agora_ms);

    void redesenhar();

    // Mensagem curta no rodapé (ex.: "Salvo!") por alguns milissegundos.
    void aviso(const char* texto, uint32_t duracao_ms = 2000);

    int profundidade() const
    {
        return nivel_ + 1;
    }
    bool editando() const
    {
        return editando_;
    }
    bool em_tela_viva() const
    {
        return vivo_ != nullptr;
    }

private:
    // Cada nível aberto do menu (raiz, submenu, sub-submenu...) fica numa pilha.
    struct Nivel
    {
        const Item* itens;
        int n;
        int sel;  // item mostrado no carrossel
        const char* titulo;
    };

    void mover(int delta);
    void abrir_tela(const Item* it);
    void chamar_tela(int ev);

    Nivel pilha_[MENU_PROFUNDIDADE_MAX];
    int nivel_ = 0;
    bool editando_ = false;
    const Item* vivo_ = nullptr;  // tela viva/interativa aberta (nullptr = mostrando lista)
    char vivo_linhas_[MENU_LINHAS_VISIVEIS][MENU_TEXTO_MAX] = {};
    int vivo_n_ = 0;
    uint32_t agora_ = 0;
    uint32_t t_vivo_ = 0;
    uint32_t t_aviso_fim_ = 0;
    bool tem_aviso_ = false;
    char aviso_[MENU_TEXTO_MAX] = {0};
    Tela* tela_ = nullptr;
};

}  // namespace ui
