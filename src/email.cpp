// =====================================================================
//  email.cpp - envio do relatório numa tarefa do FreeRTOS (núcleo 0)
//  ESP32 -> Firebase (HTTPS/JSON) -> Google Apps Script -> e-mail
//  O loop (núcleo 1) monta o JSON e só notifica a tarefa: a esteira não
//  espera pela rede. Configuração no config.h.
// =====================================================================
#include "projeto.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>

static TaskHandle_t tarefa = nullptr;
static volatile bool ocupado = false;
static const char* volatile situacao = "Nada enviado";  // só textos fixos: troca segura entre núcleos
static char dados[700];                                  // relatório em JSON (montado no núcleo 1)
static char wifi_nome[33];  // cópia do Wi-Fi salvo pela página (rede.cpp)
static char wifi_senha[65];

// O que já foi para a nuvem (só o núcleo 1 mexe nestes números). Cada envio
// manda só a DIFERENÇA desde o último envio que deu certo: assim nenhuma tampa
// é contada duas vezes no relatório semanal/mensal.
static uint32_t ja_enviado[NUM_DESTINOS];
static uint32_t ja_enviado_tempo_ms = 0;
static uint32_t na_fila[NUM_DESTINOS];  // valores do envio em andamento
static uint32_t na_fila_tempo_ms = 0;
static volatile bool ultimo_ok = false;  // a tarefa avisa que o último envio deu certo

// ---------------------------------------------------------------------
//  1) GRAVA NO FIREBASE (HTTPS POST)
//  POST em /sessoes.json cria uma sessão nova com um código único.
// ---------------------------------------------------------------------
static bool enviar_firebase()
{
    WiFiClientSecure seguro;
    seguro.setInsecure();  // não confere o certificado do servidor (simplificação do protótipo)
    HTTPClient http;
    String url = String(FIREBASE_URL) + "/sessoes.json";
    if (FIREBASE_SEGREDO[0] != '\0')
    {
        url += String("?auth=") + FIREBASE_SEGREDO;
    }
    if (!http.begin(seguro, url))
    {
        situacao = "Erro: servidor";
        return false;
    }
    http.setTimeout(EMAIL_TIMEOUT_MS);
    http.addHeader("Content-Type", "application/json");
    const int codigo = http.POST((uint8_t*)dados, strlen(dados));
    const String resposta = http.getString();
    http.end();
    Serial.printf("  [firebase] codigo %d: %s\n", codigo, resposta.c_str());

    if (codigo == 200)  // resposta: {"name":"-Nxyz..."} (o código do relatório)
    {
        return true;
    }
    if (codigo == 401)
    {
        situacao = "Erro: permissao";  // regras do banco ou segredo errado
    }
    else
    {
        situacao = (codigo > 0) ? "Erro: servico" : "Erro: internet";
    }
    return false;
}

// ---------------------------------------------------------------------
//  2) WI-FI COM INTERNET (o ponto de acesso do ESP continua no ar)
// ---------------------------------------------------------------------
static bool conectar_internet()
{
    WiFi.mode(rede_ligada() ? WIFI_AP_STA : WIFI_STA);
    WiFi.begin(wifi_nome, wifi_senha);
    const uint32_t inicio = millis();
    while (WiFi.status() != WL_CONNECTED)
    {
        if (millis() - inicio > EMAIL_WIFI_TIMEOUT_MS)
        {
            situacao = "Erro: sem Wi-Fi";
            return false;
        }
        delay(200);  // dentro da tarefa: libera o núcleo 0 para o Wi-Fi
    }
    Serial.printf("[relatorio] conectado em '%s' (IP %s)\n", wifi_nome, WiFi.localIP().toString().c_str());
    return true;
}

static void desconectar_internet()
{
    WiFi.disconnect(false);
    WiFi.mode(rede_ligada() ? WIFI_AP_STA : WIFI_OFF);
}

// ---------------------------------------------------------------------
//  3) A TAREFA DO NÚCLEO 0
// ---------------------------------------------------------------------
static void tarefa_relatorio(void*)
{
    for (;;)
    {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  // dorme até alguém pedir um envio
        situacao = "Conectando...";
        Serial.printf("[relatorio] enviando (nucleo %d)\n", xPortGetCoreID());
        if (conectar_internet())
        {
            situacao = "Enviando...";
            if (enviar_firebase())
            {
                situacao = "Enviado!";  // o Apps Script junta no relatório semanal/mensal
                ultimo_ok = true;
            }
        }
        desconectar_internet();
        Serial.printf("[relatorio] %s\n", (const char*)situacao);
        ocupado = false;
    }
}

// ---------------------------------------------------------------------
//  4) O QUE O RESTO DO PROGRAMA USA
// ---------------------------------------------------------------------
void email_iniciar()
{
    if (!RELATORIO_LIGADO)
    {
        situacao = "Envio desligado";
        return;
    }
    // núcleo 0, prioridade 1 (baixa). Pilha grande porque o HTTPS usa bastante.
    xTaskCreatePinnedToCore(tarefa_relatorio, "relatorio", EMAIL_PILHA, nullptr, 1, &tarefa, 0);
}

bool email_enviar_relatorio()
{
    if (!RELATORIO_LIGADO || ocupado)
    {
        return false;
    }
    if (rede_email_atual()[0] == '\0')
    {
        situacao = "Escolha o e-mail";
        return false;
    }
    if (rede_internet_nome()[0] == '\0')
    {
        situacao = "Salve o Wi-Fi";
        return false;
    }
    // O último envio deu certo? Então aquelas tampas já estão na nuvem.
    if (ultimo_ok)
    {
        memcpy(ja_enviado, na_fila, sizeof(ja_enviado));
        ja_enviado_tempo_ms = na_fila_tempo_ms;
        ultimo_ok = false;
    }

    // Sessão = o que foi separado desde o último envio
    uint32_t novo[NUM_DESTINOS];
    uint32_t total_novo = 0;
    for (int k = 0; k < NUM_DESTINOS; k++)
    {
        na_fila[k] = contagem(k);
        novo[k] = na_fila[k] - ja_enviado[k];
        total_novo += novo[k];
    }
    if (total_novo == 0)
    {
        situacao = "Nada novo";
        return false;
    }
    na_fila_tempo_ms = separacao_tempo_ms();
    const uint32_t tempo_s = (na_fila_tempo_ms - ja_enviado_tempo_ms) / 1000;
    strncpy(wifi_nome, rede_internet_nome(), sizeof(wifi_nome) - 1);
    strncpy(wifi_senha, rede_internet_senha(), sizeof(wifi_senha) - 1);

    // Monta a sessão AQUI (núcleo 1). Exemplo:
    // {"email":"a@b.com","tempo_s":600,"metal":3,"peso_metal_g":7.5,"descartadas":2,
    //  "peso_descartadas_g":5.0,"cores":[{"nome":"Branca","n":10,"peso_g":25.0},...],
    //  "hora":{".sv":"timestamp"}}      ({".sv":"timestamp"} = hora do servidor)
    int n = snprintf(dados, sizeof(dados),
                     "{\"email\":\"%s\",\"tempo_s\":%lu,\"metal\":%lu,\"peso_metal_g\":%.1f,"
                     "\"descartadas\":%lu,\"peso_descartadas_g\":%.1f,\"cores\":[",
                     rede_email_atual(), (unsigned long)tempo_s, (unsigned long)novo[DEST_METAL],
                     novo[DEST_METAL] * PESO_TAMPA_METAL_G, (unsigned long)novo[DEST_INDEFINIDA],
                     novo[DEST_INDEFINIDA] * PESO_TAMPA_PLASTICO_G);
    for (int c = 0; c < NUM_CORES && n < (int)sizeof(dados); c++)
    {
        const uint32_t q = novo[DESTINO_DA_COR(c)];
        n += snprintf(dados + n, sizeof(dados) - n, "%s{\"nome\":\"%s\",\"n\":%lu,\"peso_g\":%.1f}", c ? "," : "",
                      NOMES_DESTINO[DESTINO_DA_COR(c)], (unsigned long)q, q * PESO_TAMPA_PLASTICO_G);
    }
    if (n < (int)sizeof(dados))
    {
        snprintf(dados + n, sizeof(dados) - n, "],\"hora\":{\".sv\":\"timestamp\"}}");
    }
    ocupado = true;
    situacao = "Na fila...";
    xTaskNotifyGive(tarefa);  // acorda a tarefa no núcleo 0
    return true;
}

void email_contagem_zerada()
{
    memset(ja_enviado, 0, sizeof(ja_enviado));
    memset(na_fila, 0, sizeof(na_fila));
    ja_enviado_tempo_ms = 0;
    na_fila_tempo_ms = 0;
}

bool email_ocupado()
{
    return ocupado;
}

const char* email_situacao()
{
    return situacao;
}
