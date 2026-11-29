#include "cor_math.h"
#include <math.h>

namespace cormath
{

static const float INFINITO = 1.0e30f;

// ---------------------------------------------------------------------
//  Estatística básica
// ---------------------------------------------------------------------
float mediana(float* v, int n)
{
    if (n <= 0)
        return 0.0f;
    for (int i = 1; i < n; i++)
    {  // ordenação por inserção (vetores pequenos)
        const float x = v[i];
        int j = i - 1;
        while (j >= 0 && v[j] > x)
        {
            v[j + 1] = v[j];
            j--;
        }
        v[j + 1] = x;
    }
    return (n % 2 == 1) ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
}

float mediana3(float a, float b, float c)
{
    float v[3] = {a, b, c};
    return mediana(v, 3);
}

// ---------------------------------------------------------------------
//  Normalização e representação
// ---------------------------------------------------------------------
float normalizar(float contagem, float ganho_x, float tint_ms)
{
    const float divisor = ganho_x * tint_ms;
    return (divisor > 0.0f) ? contagem / divisor : 0.0f;
}

bool calcular_z(const float I[NUM_CANAIS], float z[NUM_COMP])
{
    float B = 0.0f;
    for (int i = 0; i < NUM_CANAIS; i++)
        B += I[i];
    if (!(B > 0.0f))
    {  // também rejeita NaN
        for (int i = 0; i < NUM_COMP; i++)
            z[i] = 0.0f;
        return false;
    }
    for (int i = 0; i < NUM_CANAIS; i++)
        z[i] = I[i] / B;      // proporção p_i
    z[NUM_CANAIS] = logf(B);  // brilho ln B
    return true;
}

// ---------------------------------------------------------------------
//  Detector de tampa
// ---------------------------------------------------------------------
void detector_iniciar(Detector& d, float b0, float sigma0, float lambda, float k_entrada, float k_saida,
                      float sigma_min)
{
    d.b = b0;
    d.s2 = sigma0 * sigma0;
    d.lambda = lambda;
    d.k_entrada = k_entrada;
    d.k_saida = k_saida;
    d.sigma_min = sigma_min;
    d.presente = false;
}

float detector_sigma(const Detector& d)
{
    const float s = sqrtf(d.s2);
    return (s > d.sigma_min) ? s : d.sigma_min;
}

int detector_atualizar(Detector& d, float x)
{
    const float desvio = fabsf(x - d.b);
    const float sigma = detector_sigma(d);

    if (d.presente)
    {
        // Fundo congelado enquanto houver tampa. Só sai quando voltar a menos de k_saida·σ.
        if (desvio < d.k_saida * sigma)
        {
            d.presente = false;
            return EVT_SAIU;
        }
        return EVT_NENHUM;
    }

    if (desvio > d.k_entrada * sigma)
    {
        d.presente = true;  // chegou: esta leitura NÃO entra no fundo
        return EVT_CHEGOU;
    }

    // Câmara vazia: atualiza a variância (com o fundo ANTERIOR) e depois o fundo
    d.s2 = d.lambda * (x - d.b) * (x - d.b) + (1.0f - d.lambda) * d.s2;
    d.b = d.lambda * x + (1.0f - d.lambda) * d.b;
    return EVT_NENHUM;
}

// ---------------------------------------------------------------------
//  Modelo de cor
// ---------------------------------------------------------------------
bool modelo_calibrar(const float z[][NUM_COMP], int n, float sigma_min_prop, float sigma_min_lnB, Modelo& m)
{
    m.valido = false;
    m.n = 0;
    if (n < 3 || n > 256 || !(sigma_min_prop > 0.0f) || !(sigma_min_lnB > 0.0f))
        return false;

    float coluna[256];
    for (int k = 0; k < NUM_COMP; k++)
    {
        for (int j = 0; j < n; j++)
            coluna[j] = z[j][k];
        const float mu = mediana(coluna, n);  // μ = mediana
        for (int j = 0; j < n; j++)
            coluna[j] = fabsf(z[j][k] - mu);
        const float mad = mediana(coluna, n);  // MAD
        const float piso = (k == NUM_CANAIS) ? sigma_min_lnB : sigma_min_prop;
        const float sigma = 1.4826f * mad;  // σ robusto
        m.mu[k] = mu;
        m.sigma[k] = (sigma > piso) ? sigma : piso;
    }
    m.n = n;
    m.valido = true;
    return true;
}

float distancia(const Modelo& m, const float z[NUM_COMP])
{
    float soma = 0.0f;
    for (int k = 0; k < NUM_COMP; k++)
    {
        const float q = (z[k] - m.mu[k]) / m.sigma[k];
        soma += q * q;
    }
    return sqrtf(soma);
}

// ---------------------------------------------------------------------
//  Decisão
// ---------------------------------------------------------------------
Decisao decidir(const Modelo* modelos, int n_modelos, const float z[NUM_COMP], float T, float fator_margem,
                float* distancias_saida)
{
    Decisao r;
    r.cor = -1;
    r.melhor = -1;
    r.d_min = INFINITO;
    r.d_segunda = INFINITO;
    r.motivo = DEC_SEM_MODELO;

    for (int i = 0; i < n_modelos; i++)
    {
        if (distancias_saida)
            distancias_saida[i] = -1.0f;  // -1 = modelo não calibrado
        if (!modelos[i].valido)
            continue;
        const float d = distancia(modelos[i], z);
        if (distancias_saida)
            distancias_saida[i] = d;
        if (d < r.d_min)
        {  // novo melhor: o antigo vira o 2º
            r.d_segunda = r.d_min;
            r.d_min = d;
            r.melhor = i;
        }
        else if (d < r.d_segunda)
        {
            r.d_segunda = d;
        }
    }
    if (r.melhor < 0)
        return r;  // nenhum modelo válido

    if (r.d_min > T)
        r.motivo = DEC_LONGE;
    else if (r.d_segunda < fator_margem * r.d_min)
        r.motivo = DEC_AMBIGUA;
    else
    {
        r.motivo = DEC_OK;
        r.cor = r.melhor;
    }
    return r;
}

// ---------------------------------------------------------------------
//  Debounce do indutivo
// ---------------------------------------------------------------------
void debounce_iniciar(DebounceMetal& d, int n_necessario)
{
    d.n_necessario = (n_necessario < 1) ? 1 : n_necessario;
    d.contagem = 0;
    d.ultimo_bruto = false;
    d.estado = false;
}

bool debounce_atualizar(DebounceMetal& d, bool leitura_bruta)
{
    if (leitura_bruta == d.ultimo_bruto)
    {
        if (d.contagem < d.n_necessario)
            d.contagem++;
    }
    else
    {
        d.ultimo_bruto = leitura_bruta;  // mudou: recomeça a contagem
        d.contagem = 1;
    }
    if (d.contagem >= d.n_necessario)
        d.estado = d.ultimo_bruto;
    return d.estado;
}

}  // namespace cormath
