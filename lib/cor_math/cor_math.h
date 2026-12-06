// =====================================================================
//  cor_math.h - matemática da cor (C++ puro: não usa nada do Arduino)
//
//  Ideia geral de como a máquina reconhece uma cor:
//   1. O AS7341 mede 8 faixas de luz (F1 = violeta ... F8 = vermelho).
//   2. "normalizar": divide a contagem pelo ganho e pelo tempo de medição,
//      para o número não depender da configuração do sensor.
//   3. "calcular_impressao_digital": transforma as 8 intensidades em
//      9 números (z): a PROPORÇÃO de cada faixa (soma = 1) e o BRILHO (ln B).
//      A proporção diz "qual é a cor"; o brilho diz "clara ou escura".
//   4. Calibração: mede 8 tampas de uma cor e guarda, para cada um dos 9
//      números, o valor típico (μ, a mediana) e o quanto ele varia (σ).
//   5. Classificação: para uma tampa nova, calcula a "distância" D até
//      cada cor calibrada. Quanto menor D, mais parecida. Aceita a mais
//      parecida se D for pequeno o suficiente (limiar T) e se a segunda
//      mais parecida estiver bem mais longe (margem).
// =====================================================================
#pragma once

namespace cormath
{

const int QUANTIDADE_CANAIS = 8;                          // F1..F8
const int TAMANHO_IMPRESSAO_DIGITAL = QUANTIDADE_CANAIS + 1;  // 8 proporções + o brilho

// ---------------------------------------------------------------------
//  Estatística básica
// ---------------------------------------------------------------------
// Mediana dos 'quantidade' valores: o valor do meio depois de ordenar.
// ATENÇÃO: ordena o próprio vetor recebido.
float mediana(float* valores, int quantidade);

// ---------------------------------------------------------------------
//  Normalização e impressão digital da cor
// ---------------------------------------------------------------------
// Intensidade = contagem / (ganho × tempo de integração)
float normalizar(float contagem, float ganho_multiplicador, float tempo_integracao_ms);

// Preenche z[0..7] com a proporção de cada canal (intensidade / soma) e
// z[8] com ln(soma). Devolve false se a soma for zero (leitura inválida).
bool calcular_impressao_digital(const float intensidades[QUANTIDADE_CANAIS],
                                float impressao_digital[TAMANHO_IMPRESSAO_DIGITAL]);

// ---------------------------------------------------------------------
//  Modelo de uma cor (o que a calibração "aprendeu")
// ---------------------------------------------------------------------
struct ModeloDaCor
{
    float valor_tipico[TAMANHO_IMPRESSAO_DIGITAL];  // μ: mediana de cada número nas amostras
    float variacao[TAMANHO_IMPRESSAO_DIGITAL];      // σ: o quanto cada número costuma variar
    int quantidade_amostras;                        // quantas tampas foram medidas
    bool valido;                                    // true = esta cor está calibrada
};

// Cria o modelo a partir das amostras (precisa de pelo menos 3).
// σ = 1,4826 × MAD (desvio robusto: não é estragado por uma amostra ruim),
// com um valor mínimo para não dividir por quase zero depois.
bool calibrar_modelo(const float amostras[][TAMANHO_IMPRESSAO_DIGITAL], int quantidade_amostras,
                     float variacao_minima_proporcoes, float variacao_minima_brilho, ModeloDaCor& modelo);

// Distância entre a tampa e a cor: raiz da soma de ((z - μ) / σ)² nos 9 números.
// Uma tampa da própria cor costuma dar D perto de 3 (raiz de 9).
float distancia_ate_cor(const ModeloDaCor& modelo, const float impressao_digital[TAMANHO_IMPRESSAO_DIGITAL]);

// ---------------------------------------------------------------------
//  Decisão: qual cor é?
// ---------------------------------------------------------------------
enum MotivoDaDecisao
{
    MOTIVO_COR_ACEITA = 0,    // achou a cor
    MOTIVO_SEM_CALIBRACAO,    // nenhuma cor calibrada
    MOTIVO_LONGE_DE_TODAS,    // a mais parecida ainda está longe demais (D > T)
    MOTIVO_AMBIGUA            // duas cores parecidas demais com a tampa
};

struct Decisao
{
    int cor_aceita;            // número da cor escolhida, ou -1 (não reconhecida)
    int cor_mais_parecida;     // a mais próxima mesmo se foi rejeitada (-1 = nenhuma calibrada)
    float menor_distancia;     // D da mais parecida
    float segunda_distancia;   // D da segunda mais parecida (1e30 se só há uma cor)
    int motivo;                // um dos MotivoDaDecisao
};

// Aceita a cor de menor D se D <= limiar_T e se a 2ª menor D >= margem × D.
// Se 'distancias_saida' não for nulo, recebe a distância até cada cor (-1 = não calibrada).
Decisao decidir_cor(const ModeloDaCor* modelos, int quantidade_modelos,
                    const float impressao_digital[TAMANHO_IMPRESSAO_DIGITAL], float limiar_T, float margem,
                    float* distancias_saida = nullptr);

}  // namespace cormath
