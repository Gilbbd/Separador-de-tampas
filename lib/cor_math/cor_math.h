// =====================================================================
//  cor_math.h - matemática da cor (C++ puro, sem Arduino)
//   1. detector_*      : há tampa? (média móvel + histerese)
//   2. mediana3        : combina 3 leituras
//   3. normalizar      : I = C / (ganho × tempo de integração)
//   4. calcular_z      : z = (p1..p8, ln B), p_i = I_i / B
//   5. modelo_calibrar : μ = mediana, σ = 1,4826 × MAD
//   6. distancia       : Mahalanobis diagonal
//   7. decidir         : menor D, com limiar T e margem
// =====================================================================
#pragma once

namespace cormath
{

const int NUM_CANAIS = 8;             // F1..F8
const int NUM_COMP = NUM_CANAIS + 1;  // 8 proporções + ln B
const int MAX_MODELOS = 12;

// ---------------------------------------------------------------------
//  Estatística básica
// ---------------------------------------------------------------------
// Mediana de v[0..n-1]. ORDENA o vetor v (use uma cópia se precisar do original).
float mediana(float* v, int n);
float mediana3(float a, float b, float c);

// ---------------------------------------------------------------------
//  Normalização e representação
// ---------------------------------------------------------------------
// I = C / (ganho x t_int): leitura independente do ganho e do tempo de integração.
float normalizar(float contagem, float ganho_x, float tint_ms);

// z[0..7] = p_i = I_i / B  (proporção de cada canal; soma = 1)
// z[8]    = ln B           (brilho),  B = I_1 + ... + I_8
// Devolve false se B <= 0 (leitura inválida); z fica zerado.
bool calcular_z(const float I[NUM_CANAIS], float z[NUM_COMP]);

// ---------------------------------------------------------------------
//  1) Detector de tampa
//  b  = fundo (média móvel exponencial),  s2 = variância móvel,  σ_b = sqrt(s2)
//    b_k  = λ x_k + (1-λ) b_(k-1)
//    s_k² = λ (x_k - b_(k-1))² + (1-λ) s_(k-1)²
//  Histerese: presente se |x-b| > k_entrada·σ_b; volta a ausente se |x-b| < k_saida·σ_b.
//  Enquanto houver tampa, o fundo NÃO é atualizado (congelado).
// ---------------------------------------------------------------------
enum EventoDetector
{
    EVT_NENHUM = 0,
    EVT_CHEGOU = 1,
    EVT_SAIU = -1
};

struct Detector
{
    float b;          // fundo
    float s2;         // variância móvel
    float lambda;     // 0 < λ < 1 (peso da leitura nova)
    float k_entrada;  // padrão 6
    float k_saida;    // padrão 3
    float sigma_min;  // piso para σ_b (evita limiar zero com fundo muito limpo)
    bool presente;
};

void detector_iniciar(Detector& d, float b0, float sigma0, float lambda, float k_entrada, float k_saida,
                      float sigma_min);
// Processa uma leitura. Devolve EVT_CHEGOU na chegada, EVT_SAIU na saída, senão EVT_NENHUM.
int detector_atualizar(Detector& d, float x);
float detector_sigma(const Detector& d);  // σ_b com o piso aplicado

// ---------------------------------------------------------------------
//  2) Modelo de uma cor
// ---------------------------------------------------------------------
struct Modelo
{
    float mu[NUM_COMP];     // mediana de cada componente
    float sigma[NUM_COMP];  // 1,4826 x MAD de cada componente (com piso)
    int n;                  // amostras usadas
    bool valido;
};

// Calibra uma cor a partir de n amostras z (n >= 3). O piso de σ é separado para as
// proporções (sigma_min_prop) e para o brilho (sigma_min_lnB).
// Devolve false se n < 3 ou os pisos forem inválidos.
bool modelo_calibrar(const float z[][NUM_COMP], int n, float sigma_min_prop, float sigma_min_lnB, Modelo& m);

// Distância de Mahalanobis diagonal. Dentro da própria cor, D fica perto de raiz(9) = 3.
float distancia(const Modelo& m, const float z[NUM_COMP]);

// ---------------------------------------------------------------------
//  3) Decisão
// ---------------------------------------------------------------------
enum MotivoDecisao
{
    DEC_OK = 0,      // cor aceita
    DEC_SEM_MODELO,  // nenhum modelo válido
    DEC_LONGE,       // D da melhor > T (cor desconhecida)
    DEC_AMBIGUA      // a 2ª melhor está perto demais (< fator x D)
};

struct Decisao
{
    int cor;          // índice aceito, ou -1 (indefinida)
    int melhor;       // índice mais próximo (mesmo se rejeitada), -1 se não há modelo
    float d_min;      // D da melhor
    float d_segunda;  // D da 2ª melhor (1e30 se há só uma cor)
    int motivo;       // MotivoDecisao
};

// Aceita a cor c* de menor D se D(c*) <= T E a 2ª menor D >= fator_margem x D(c*).
Decisao decidir(const Modelo* modelos, int n_modelos, const float z[NUM_COMP], float T, float fator_margem,
                float* distancias_saida = 0);

// ---------------------------------------------------------------------
//  Debounce do indutivo: confirma uma mudança só depois de N leituras
//  consecutivas iguais (padrão do projeto: 5).
// ---------------------------------------------------------------------
struct DebounceMetal
{
    int n_necessario;
    int contagem;
    bool ultimo_bruto;
    bool estado;  // estado confirmado (true = metal)
};

void debounce_iniciar(DebounceMetal& d, int n_necessario);
// Entrega uma leitura bruta e devolve o estado confirmado.
bool debounce_atualizar(DebounceMetal& d, bool leitura_bruta);

}  // namespace cormath
