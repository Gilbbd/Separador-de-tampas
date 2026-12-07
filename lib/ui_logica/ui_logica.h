// =====================================================================
//  ui_logica.h - lógica da interface (C++ puro: não usa nada do Arduino)
//
//  Três partes:
//   1. Quadratura: transforma os sinais CLK e DT do encoder em "girou
//      um clique para a direita/esquerda".
//   2. Botão: filtra o repique do contato e separa clique curto de longo.
//   3. Menu: uma árvore de itens mostrada como carrossel (um item por vez).
//      Girar = trocar de item, clique = entrar/confirmar, segurar = voltar.
// =====================================================================
#pragma once
#include <stdint.h>

namespace ui
{

// ---------------------------------------------------------------------
//  EVENTOS que o menu entende
//  O encoder gera ESQUERDA, DIREITA, CLIQUE e CLIQUE_LONGO.
//  ENTRAR e SAIR são avisos que o menu manda para uma tela quando ela
//  abre e quando ela fecha (para ela ligar/desligar o que precisar).
// ---------------------------------------------------------------------
enum Evento
{
    EVENTO_NADA = 0,          // nada aconteceu (ou "só atualize a tela")
    EVENTO_ESQUERDA = 1,      // girou um clique para a esquerda
    EVENTO_DIREITA = 2,       // girou um clique para a direita
    EVENTO_CLIQUE = 3,        // apertou e soltou o botão
    EVENTO_CLIQUE_LONGO = 4,  // segurou o botão (= voltar)
    EVENTO_ENTRAR = 5,        // a tela acabou de abrir
    EVENTO_SAIR = 6           // a tela vai fechar
};

// =====================================================================
//  1) QUADRATURA DO ENCODER
//  Estado = (CLK << 1) | DT. Girando para um lado a sequência é
//  00 -> 01 -> 11 -> 10 -> 00. Cada mudança vale +1 ou -1 e quatro
//  mudanças seguidas no mesmo sentido formam UM clique do encoder.
// =====================================================================
struct DecodificadorEncoder
{
    uint8_t estado_anterior;          // último estado lido: (CLK << 1) | DT
    int8_t transicoes_acumuladas;     // soma das mudanças até completar um clique
    int8_t transicoes_por_clique;     // 4 na maioria dos KY-040 (alguns usam 2)
    bool inverter_sentido;            // troca direita/esquerda se o encoder estiver "ao contrário"
};

void encoder_decodificador_iniciar(DecodificadorEncoder& decodificador, uint8_t estado_inicial,
                                   int transicoes_por_clique, bool inverter_sentido);

// Chamar a cada mudança nos pinos. Devolve +1 (direita) ou -1 (esquerda)
// quando completa UM clique; senão devolve 0.
int8_t encoder_decodificador_atualizar(DecodificadorEncoder& decodificador, uint8_t estado_novo);

// =====================================================================
//  2) BOTÃO (antirrepique, clique curto e clique longo)
// =====================================================================
enum ResultadoBotao
{
    BOTAO_NADA = 0,
    BOTAO_CLIQUE_CURTO = 1,  // apertou e soltou antes do tempo longo (avisa AO SOLTAR)
    BOTAO_CLIQUE_LONGO = 2   // ficou apertado pelo tempo longo (avisa NA HORA, uma vez)
};

struct EstadoBotao
{
    bool apertado_confirmado;         // estado já filtrado (true = apertado)
    bool ultima_leitura;              // última leitura crua do pino
    uint32_t momento_ultima_mudanca_ms;  // quando a leitura crua mudou pela última vez
    uint32_t momento_que_apertou_ms;     // quando o aperto foi confirmado
    bool clique_longo_ja_avisado;     // para avisar o clique longo só uma vez
    uint16_t tempo_antirrepique_ms;   // tempo que a leitura tem que ficar parada
    uint16_t tempo_clique_longo_ms;   // tempo apertado para virar clique longo
};

void botao_iniciar(EstadoBotao& botao, uint16_t tempo_antirrepique_ms, uint16_t tempo_clique_longo_ms);

// Chamar sempre, com a leitura atual (true = apertado) e o tempo atual em ms.
int botao_atualizar(EstadoBotao& botao, bool esta_apertado, uint32_t agora_ms);

// =====================================================================
//  3) MENU
// =====================================================================
const int MENU_PROFUNDIDADE_MAXIMA = 4;  // submenu dentro de submenu, até 4 níveis
const int MENU_LINHAS_POR_TELA = 5;      // linhas de uma tela de texto (letra pequena)
const int MENU_TAMANHO_TEXTO = 24;       // tamanho de cada linha (o OLED mostra 21 letras)

// "Molde" de uma tela: o menu só chama estas duas funções para desenhar.
// Quem desenha de verdade é a TelaOled ou a TelaSerial (src/interface.cpp).
class Tela
{
public:
    virtual ~Tela()
    {
    }
    // Carrossel: mostra o item 'posicao' de 'total'. 'valor' = nullptr se o item não tem número.
    virtual void desenhar_item(const char* titulo, int posicao, int total, const char* nome_item,
                               const char* valor, bool editando, const char* rodape) = 0;
    // Tela de texto: linhas já montadas pela própria tela.
    virtual void desenhar_linhas(const char* titulo, const char* const* linhas, int quantidade_linhas,
                                 const char* rodape) = 0;
};

// Quebra um texto em linhas de até 'largura' letras sem cortar palavras.
// Ex.: ("Calibrar cores", 10) -> "Calibrar" / "cores". Devolve quantas linhas usou.
int quebrar_texto_em_linhas(const char* texto, int largura, char saida[][MENU_TAMANHO_TEXTO],
                            int maximo_linhas);

// Tipos de item do menu
enum TipoItem
{
    ITEM_SUBMENU = 0,  // abre outra lista de itens
    ITEM_ACAO = 1,     // executa uma função ao clicar
    ITEM_VALOR = 2,    // número que se muda girando (clique entra e sai da edição)
    ITEM_VIVO = 3,     // tela de texto que se atualiza sozinha (clique sai)
    ITEM_TELA = 4      // tela interativa: recebe giro e clique (segurar sai)
};

typedef void (*FuncaoAcao)();                 // ITEM_ACAO
typedef int32_t (*FuncaoLerValor)();          // ITEM_VALOR: devolve o valor atual
typedef void (*FuncaoEscreverValor)(int32_t); // ITEM_VALOR: grava o valor novo
// ITEM_VIVO/ITEM_TELA: recebe o evento, escreve as linhas e devolve quantas escreveu.
typedef int (*FuncaoTela)(int evento, char linhas[][MENU_TAMANHO_TEXTO], int maximo_linhas);

struct Item
{
    const char* titulo;
    int tipo;                       // um dos TipoItem
    const Item* filhos;             // SUBMENU: a lista que ele abre
    int quantidade_filhos;
    FuncaoAcao acao;                // ACAO
    FuncaoLerValor ler;             // VALOR
    FuncaoEscreverValor escrever;   // VALOR
    int32_t minimo, maximo, passo;  // VALOR: limites e quanto muda por clique
    int casas_decimais;             // VALOR: 1 = mostra 175 como "17.5"
    const char* const* nomes;       // VALOR: se não for nulo, mostra nomes[valor] em vez do número
    FuncaoTela tela;                // VIVO e TELA
};

// Funções que montam os itens (deixam a árvore em interface.cpp fácil de ler).
// O "N" do item_submenu é a quantidade de filhos: o compilador conta sozinho.
template <int N> constexpr Item item_submenu(const char* titulo, const Item (&filhos)[N])
{
    return Item{titulo, ITEM_SUBMENU, filhos, N, nullptr, nullptr, nullptr, 0, 0, 0, 0, nullptr, nullptr};
}
constexpr Item item_acao(const char* titulo, FuncaoAcao acao)
{
    return Item{titulo, ITEM_ACAO, nullptr, 0, acao, nullptr, nullptr, 0, 0, 0, 0, nullptr, nullptr};
}
// Número que se muda girando
constexpr Item item_valor(const char* titulo, FuncaoLerValor ler, FuncaoEscreverValor escrever, int32_t minimo,
                          int32_t maximo, int32_t passo, int casas_decimais = 0)
{
    return Item{titulo, ITEM_VALOR, nullptr, 0, nullptr, ler, escrever, minimo, maximo, passo, casas_decimais,
                nullptr, nullptr};
}
// Escolha numa lista de nomes (ex.: {"nao", "sim"} ou os nomes das cores). O valor
// guardado é a posição na lista (0, 1, 2...), mas a tela mostra o nome.
constexpr Item item_escolha(const char* titulo, FuncaoLerValor ler, FuncaoEscreverValor escrever,
                            const char* const* nomes, int quantidade_nomes)
{
    return Item{titulo, ITEM_VALOR, nullptr, 0, nullptr, ler, escrever, 0, quantidade_nomes - 1, 1, 0, nomes,
                nullptr};
}
constexpr Item item_vivo(const char* titulo, FuncaoTela tela)
{
    return Item{titulo, ITEM_VIVO, nullptr, 0, nullptr, nullptr, nullptr, 0, 0, 0, 0, nullptr, tela};
}
constexpr Item item_tela(const char* titulo, FuncaoTela tela)
{
    return Item{titulo, ITEM_TELA, nullptr, 0, nullptr, nullptr, nullptr, 0, 0, 0, 0, nullptr, tela};
}

class Menu
{
public:
    void iniciar(const Item* itens_raiz, int quantidade_itens_raiz, const char* titulo_raiz, Tela* tela);
    void tratar_evento(int evento);           // um evento do encoder; redesenha se algo mudou
    void atualizar(uint32_t agora_ms);        // chamar sempre: atualiza telas vivas e avisos
    void redesenhar();
    void mostrar_aviso(const char* texto, uint32_t duracao_ms = 2000);  // mensagem curta no rodapé

private:
    // Cada nível aberto (raiz, submenu, sub-submenu...) fica guardado numa pilha
    struct NivelAberto
    {
        const Item* itens;
        int quantidade_itens;
        int item_selecionado;  // qual item o carrossel está mostrando
        const char* titulo;
    };

    void girar_carrossel(int quantidade);
    void abrir_tela(const Item* item);
    void chamar_funcao_da_tela(int evento);

    NivelAberto pilha_niveis_[MENU_PROFUNDIDADE_MAXIMA];
    int nivel_atual_ = 0;
    bool editando_valor_ = false;
    const Item* tela_aberta_ = nullptr;  // tela de texto aberta (nullptr = mostrando lista)
    char linhas_da_tela_[MENU_LINHAS_POR_TELA][MENU_TAMANHO_TEXTO] = {};
    int quantidade_linhas_da_tela_ = 0;
    uint32_t agora_ms_ = 0;
    uint32_t momento_ultima_atualizacao_tela_ms_ = 0;
    uint32_t momento_fim_do_aviso_ms_ = 0;
    bool tem_aviso_ = false;
    char texto_do_aviso_[MENU_TAMANHO_TEXTO] = {0};
    Tela* tela_ = nullptr;
};

}  // namespace ui
