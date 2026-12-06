// =====================================================================
//  cor_math.cpp - contas da cor (explicação geral no cor_math.h)
// =====================================================================
#include "cor_math.h"
#include <math.h>

namespace cormath
{

static const float DISTANCIA_INFINITA = 1.0e30f;  // "mais longe que qualquer cor"

// ---------------------------------------------------------------------
//  Mediana: ordena (ordenação por inserção, boa para vetores pequenos)
//  e pega o valor do meio.
// ---------------------------------------------------------------------
float mediana(float* valores, int quantidade)
{
    if (quantidade <= 0)
    {
        return 0.0f;  // nada para ordenar
    }
    // Ordenação por inserção: cada valor "anda para a esquerda" até achar seu lugar
    for (int indice_atual = 1; indice_atual < quantidade; indice_atual++)
    {
        const float valor_para_inserir = valores[indice_atual];
        int indice_comparado = indice_atual - 1;
        while (indice_comparado >= 0 && valores[indice_comparado] > valor_para_inserir)
        {
            valores[indice_comparado + 1] = valores[indice_comparado];  // empurra o maior para a direita
            indice_comparado--;
        }
        valores[indice_comparado + 1] = valor_para_inserir;  // coloca no lugar certo
    }
    // Quantidade ímpar: o do meio. Par: a média dos dois do meio.
    if (quantidade % 2 == 1)
    {
        return valores[quantidade / 2];
    }
    return 0.5f * (valores[quantidade / 2 - 1] + valores[quantidade / 2]);
}

// ---------------------------------------------------------------------
//  Normalização: assim a mesma tampa dá o mesmo número com ganho 32x ou 64x
// ---------------------------------------------------------------------
float normalizar(float contagem, float ganho_multiplicador, float tempo_integracao_ms)
{
    const float divisor = ganho_multiplicador * tempo_integracao_ms;
    if (divisor <= 0.0f)
    {
        return 0.0f;  // evita divisão por zero
    }
    return contagem / divisor;
}

// ---------------------------------------------------------------------
//  Impressão digital: 8 proporções + brilho
// ---------------------------------------------------------------------
bool calcular_impressao_digital(const float intensidades[QUANTIDADE_CANAIS],
                                float impressao_digital[TAMANHO_IMPRESSAO_DIGITAL])
{
    // B = soma das 8 intensidades = brilho total da tampa
    float brilho_total = 0.0f;
    for (int canal = 0; canal < QUANTIDADE_CANAIS; canal++)
    {
        brilho_total += intensidades[canal];
    }
    // "!(B > 0)" também pega o caso de B ser NaN (número inválido)
    if (!(brilho_total > 0.0f))
    {
        for (int i = 0; i < TAMANHO_IMPRESSAO_DIGITAL; i++)
        {
            impressao_digital[i] = 0.0f;
        }
        return false;
    }
    // Proporção de cada canal: quanto aquela cor de luz representa do total
    for (int canal = 0; canal < QUANTIDADE_CANAIS; canal++)
    {
        impressao_digital[canal] = intensidades[canal] / brilho_total;
    }
    // Último número: logaritmo do brilho (o log "achata" a diferença entre claro e escuro)
    impressao_digital[QUANTIDADE_CANAIS] = logf(brilho_total);
    return true;
}

// ---------------------------------------------------------------------
//  Calibração: μ = mediana e σ = 1,4826 × MAD para cada um dos 9 números
//  MAD = mediana dos desvios |amostra - μ|. O fator 1,4826 faz o MAD valer
//  o mesmo que um desvio padrão comum quando os dados são "normais".
// ---------------------------------------------------------------------
bool calibrar_modelo(const float amostras[][TAMANHO_IMPRESSAO_DIGITAL], int quantidade_amostras,
                     float variacao_minima_proporcoes, float variacao_minima_brilho, ModeloDaCor& modelo)
{
    modelo.valido = false;
    modelo.quantidade_amostras = 0;
    const int MAXIMO_AMOSTRAS = 64;
    if (quantidade_amostras < 3 || quantidade_amostras > MAXIMO_AMOSTRAS)
    {
        return false;  // com menos de 3 amostras não dá para estimar a variação
    }

    float coluna[MAXIMO_AMOSTRAS];  // os valores de UM número em todas as amostras
    for (int numero = 0; numero < TAMANHO_IMPRESSAO_DIGITAL; numero++)
    {
        // 1) Valor típico μ = mediana da coluna
        for (int amostra = 0; amostra < quantidade_amostras; amostra++)
        {
            coluna[amostra] = amostras[amostra][numero];
        }
        const float valor_tipico = mediana(coluna, quantidade_amostras);

        // 2) MAD = mediana dos desvios até μ
        for (int amostra = 0; amostra < quantidade_amostras; amostra++)
        {
            coluna[amostra] = fabsf(amostras[amostra][numero] - valor_tipico);
        }
        const float mad = mediana(coluna, quantidade_amostras);

        // 3) σ com piso: o último número (brilho) tem um piso diferente
        const bool e_o_brilho = (numero == QUANTIDADE_CANAIS);
        const float variacao_minima = e_o_brilho ? variacao_minima_brilho : variacao_minima_proporcoes;
        const float variacao = 1.4826f * mad;
        modelo.valor_tipico[numero] = valor_tipico;
        modelo.variacao[numero] = (variacao > variacao_minima) ? variacao : variacao_minima;
    }
    modelo.quantidade_amostras = quantidade_amostras;
    modelo.valido = true;
    return true;
}

// ---------------------------------------------------------------------
//  Distância: cada diferença é dividida pela variação daquele número.
//  Assim um número que varia pouco "pesa" mais (é mais confiável).
// ---------------------------------------------------------------------
float distancia_ate_cor(const ModeloDaCor& modelo, const float impressao_digital[TAMANHO_IMPRESSAO_DIGITAL])
{
    float soma_dos_quadrados = 0.0f;
    for (int numero = 0; numero < TAMANHO_IMPRESSAO_DIGITAL; numero++)
    {
        const float diferenca_em_sigmas =
            (impressao_digital[numero] - modelo.valor_tipico[numero]) / modelo.variacao[numero];
        soma_dos_quadrados += diferenca_em_sigmas * diferenca_em_sigmas;
    }
    return sqrtf(soma_dos_quadrados);
}

// ---------------------------------------------------------------------
//  Decisão
// ---------------------------------------------------------------------
Decisao decidir_cor(const ModeloDaCor* modelos, int quantidade_modelos,
                    const float impressao_digital[TAMANHO_IMPRESSAO_DIGITAL], float limiar_T, float margem,
                    float* distancias_saida)
{
    Decisao decisao;
    decisao.cor_aceita = -1;
    decisao.cor_mais_parecida = -1;
    decisao.menor_distancia = DISTANCIA_INFINITA;
    decisao.segunda_distancia = DISTANCIA_INFINITA;
    decisao.motivo = MOTIVO_SEM_CALIBRACAO;

    // Passa por todas as cores guardando a 1ª e a 2ª menores distâncias
    for (int cor = 0; cor < quantidade_modelos; cor++)
    {
        if (distancias_saida != nullptr)
        {
            distancias_saida[cor] = -1.0f;  // -1 = esta cor não está calibrada
        }
        if (!modelos[cor].valido)
        {
            continue;  // pula cores não calibradas
        }
        const float distancia = distancia_ate_cor(modelos[cor], impressao_digital);
        if (distancias_saida != nullptr)
        {
            distancias_saida[cor] = distancia;
        }
        if (distancia < decisao.menor_distancia)
        {
            // Achou uma mais parecida: a que era a 1ª vira a 2ª
            decisao.segunda_distancia = decisao.menor_distancia;
            decisao.menor_distancia = distancia;
            decisao.cor_mais_parecida = cor;
        }
        else if (distancia < decisao.segunda_distancia)
        {
            decisao.segunda_distancia = distancia;  // não é a melhor, mas é a 2ª melhor
        }
    }

    if (decisao.cor_mais_parecida < 0)
    {
        return decisao;  // nenhuma cor calibrada
    }
    if (decisao.menor_distancia > limiar_T)
    {
        decisao.motivo = MOTIVO_LONGE_DE_TODAS;  // nem a mais parecida é parecida o bastante
    }
    else if (decisao.segunda_distancia < margem * decisao.menor_distancia)
    {
        decisao.motivo = MOTIVO_AMBIGUA;  // duas cores quase empatadas: melhor não arriscar
    }
    else
    {
        decisao.motivo = MOTIVO_COR_ACEITA;
        decisao.cor_aceita = decisao.cor_mais_parecida;
    }
    return decisao;
}

}  // namespace cormath
