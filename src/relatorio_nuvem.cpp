// =====================================================================
//  relatorio_nuvem.cpp - envio do relatório para a internet
//
//  Caminho dos dados:
//    ESP32 --HTTPS--> Firebase (banco de dados)
//          --HTTPS--> Gatilho (Web App do Google Apps Script) --> e-mail
//
//  O que fica no Firebase:
//    /configuracao/email_destino   quem recebe os relatórios (troque aqui
//                                  ou pela página do ESP)
//    /sessoes/<código>             uma sessão por envio: quantidade e peso
//                                  de cada cor, metal, descartadas e tempo
//
//  Por que uma "tarefa" no núcleo 0?
//  O ESP32 tem dois núcleos. O loop() roda no núcleo 1 e controla a esteira.
//  Conectar no Wi-Fi e falar HTTPS demora segundos; se fosse no loop(), a
//  esteira travaria. Então o loop() só monta os dados e "acorda" esta tarefa,
//  que faz o trabalho demorado no núcleo 0, em paralelo.
// =====================================================================
#include "projeto.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>  // conexão HTTPS (criptografada)
#include <HTTPClient.h>        // pedidos GET/POST/PUT

// --- Comunicação entre o loop (núcleo 1) e a tarefa (núcleo 0) ---
static TaskHandle_t tarefa_de_envio = nullptr;           // "endereço" da tarefa, para acordá-la
static volatile bool tarefa_esta_ocupada = false;        // volatile = pode mudar no outro núcleo
static volatile bool tem_sessao_para_enviar = false;     // o loop pediu para enviar uma sessão
static volatile bool email_precisa_ir_para_banco = false;  // o e-mail mudou na página
// Só textos fixos (entre aspas) vão aqui: trocar um ponteiro é seguro entre núcleos
static const char* volatile situacao_atual = "Nada enviado";

static char sessao_em_json[700];        // a sessão já montada em JSON (feita no núcleo 1)
static char wifi_internet_nome[33];     // cópia do Wi-Fi salvo na página
static char wifi_internet_senha[65];

// --- Controle do que já foi enviado ---
// Cada envio manda só a DIFERENÇA desde o último envio que deu certo.
// Assim nenhuma tampa é somada duas vezes no relatório semanal/mensal.
static uint32_t ja_enviado_por_destino[QUANTIDADE_DESTINOS];
static uint32_t ja_enviado_tempo_ms = 0;
static uint32_t enviando_agora_por_destino[QUANTIDADE_DESTINOS];  // valores do envio em andamento
static uint32_t enviando_agora_tempo_ms = 0;
static volatile bool ultimo_envio_deu_certo = false;  // a tarefa avisa o loop

// =====================================================================
//  1) AJUDANTES DE HTTPS
// =====================================================================

// Monta o endereço do Firebase: base + caminho + ".json" (+ segredo, se houver)
static String endereco_firebase(const char* caminho)
{
    String endereco = String(FIREBASE_ENDERECO) + caminho + ".json";
    if (FIREBASE_SEGREDO[0] != '\0')
    {
        endereco += String("?auth=") + FIREBASE_SEGREDO;  // o segredo libera o banco fechado
    }
    return endereco;
}

// Traduz o código de resposta HTTP numa mensagem curta para a tela
static void anotar_erro_http(int codigo_resposta)
{
    if (codigo_resposta == 401 || codigo_resposta == 403)
    {
        situacao_atual = "Erro: permissao";  // regras do banco fechadas ou segredo errado
    }
    else if (codigo_resposta > 0)
    {
        situacao_atual = "Erro: servico";    // o servidor respondeu, mas com erro
    }
    else
    {
        situacao_atual = "Erro: internet";   // nem chegou no servidor
    }
}

// Faz um pedido HTTPS. 'metodo' = "POST", "PUT" ou "GET". Devolve o código HTTP
// (200 = deu certo) e coloca o texto da resposta em 'resposta'.
static int fazer_pedido_https(const char* metodo, const String& endereco, const char* corpo, String& resposta)
{
    WiFiClientSecure conexao_segura;
    conexao_segura.setInsecure();  // não confere o certificado do servidor (simplificação do protótipo)
    HTTPClient http;
    if (!http.begin(conexao_segura, endereco))
    {
        return -1;
    }
    http.setTimeout(RELATORIO_TEMPO_LIMITE_RESPOSTA_MS);
    // O Google responde o gatilho com um "redirecionamento" (código 302): seguimos ele
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    int codigo;
    if (strcmp(metodo, "GET") == 0)
    {
        codigo = http.GET();
    }
    else
    {
        http.addHeader("Content-Type", "application/json");
        codigo = http.sendRequest(metodo, (uint8_t*)corpo, strlen(corpo));
    }
    resposta = http.getString();
    http.end();
    Serial.printf("  [nuvem] %s -> codigo %d: %.120s\n", metodo, codigo, resposta.c_str());
    return codigo;
}

// =====================================================================
//  2) OS TRÊS PASSOS DO ENVIO
// =====================================================================

// Passo A: grava o e-mail de destino em /configuracao/email_destino
static bool gravar_email_destino_no_banco()
{
    const char* email = rede_email_escolhido();  // lido aqui mesmo (mudança simultânea é muito improvável)
    if (email[0] == '\0')
    {
        return true;  // nenhum e-mail escolhido na página: fica o que já estiver no banco
    }
    char corpo[TAMANHO_MAXIMO_EMAIL + 4];
    snprintf(corpo, sizeof(corpo), "\"%s\"", email);  // no JSON, um texto vai entre aspas
    String resposta;
    const int codigo = fazer_pedido_https("PUT", endereco_firebase("/configuracao/email_destino"), corpo, resposta);
    if (codigo != 200)
    {
        anotar_erro_http(codigo);
        return false;
    }
    return true;
}

// Passo B: cria uma sessão nova em /sessoes. O Firebase responde com o código
// dela, por exemplo {"name":"-Nxyz123"}; esse código vai para 'codigo_sessao'.
static bool gravar_sessao_no_banco(char* codigo_sessao, int tamanho_codigo)
{
    String resposta;
    const int codigo = fazer_pedido_https("POST", endereco_firebase("/sessoes"), sessao_em_json, resposta);
    if (codigo != 200)
    {
        anotar_erro_http(codigo);
        return false;
    }
    // Recorta o texto entre "name":" e a próxima aspa
    codigo_sessao[0] = '\0';
    const int inicio = resposta.indexOf("\"name\":\"");
    if (inicio >= 0)
    {
        const int comeco_do_codigo = inicio + 8;  // 8 = tamanho de "name":"
        const int fim = resposta.indexOf('"', comeco_do_codigo);
        if (fim > comeco_do_codigo && fim - comeco_do_codigo < tamanho_codigo)
        {
            snprintf(codigo_sessao, tamanho_codigo, "%s", resposta.substring(comeco_do_codigo, fim).c_str());
        }
    }
    return true;
}

// Passo C: chama o gatilho (Apps Script), que lê o banco e manda o e-mail na hora
static bool chamar_gatilho_do_email(const char* codigo_sessao)
{
    String endereco = String(GATILHO_APPS_SCRIPT_URL) + "?acao=relatorio&chave=" + GATILHO_CHAVE +
                      "&sessao=" + codigo_sessao;
    String resposta;
    const int codigo = fazer_pedido_https("GET", endereco, "", resposta);
    // 302 = o redirecionamento falhou, mas o script já rodou no 1º pedido: conta como enviado
    if (codigo == 302)
    {
        return true;
    }
    if (codigo != 200)
    {
        situacao_atual = "Erro: gatilho";  // endereço /exec errado ou implantação sem "Qualquer pessoa"
        return false;
    }
    // Código 200: o script respondeu. Agora confere O QUE ele respondeu.
    resposta.trim();
    if (resposta == "ok")
    {
        return true;
    }
    if (resposta == "sem destino")
    {
        situacao_atual = "Erro: sem e-mail no banco";  // escolha o e-mail na página
    }
    else if (resposta == "chave errada")
    {
        situacao_atual = "Erro: chave do gatilho";  // GATILHO_CHAVE diferente da CHAVE_GATILHO do script
    }
    else
    {
        situacao_atual = "Erro: resposta do script";
    }
    return false;
}

// =====================================================================
//  3) WI-FI COM INTERNET (a rede do próprio ESP continua no ar ao mesmo tempo)
// =====================================================================
static bool conectar_na_internet()
{
    // Se a página estiver procurando redes, espera terminar (senão a conexão falha)
    const uint32_t inicio_espera_ms = millis();
    while (WiFi.scanComplete() == WIFI_SCAN_RUNNING && millis() - inicio_espera_ms < 6000)
    {
        delay(100);
    }
    // AP_STA = ao mesmo tempo "ponto de acesso" (rede do ESP) e "estação" (cliente do roteador)
    WiFi.mode(rede_wifi_do_esp_ligado() ? WIFI_AP_STA : WIFI_STA);
    WiFi.begin(wifi_internet_nome, wifi_internet_senha);
    const uint32_t inicio_ms = millis();
    while (WiFi.status() != WL_CONNECTED)
    {
        if (millis() - inicio_ms > RELATORIO_TEMPO_LIMITE_WIFI_MS)
        {
            situacao_atual = "Erro: sem Wi-Fi";  // senha errada ou rede fora de alcance
            return false;
        }
        delay(200);  // delay dentro da tarefa libera o núcleo 0 para o próprio Wi-Fi trabalhar
    }
    Serial.printf("[nuvem] conectado em '%s' (IP %s)\n", wifi_internet_nome, WiFi.localIP().toString().c_str());
    return true;
}

static void desconectar_da_internet()
{
    WiFi.disconnect(false);  // sai do roteador (false = não desliga o rádio)
    // Com a rede do ESP ligada fica em AP_STA (a página precisa do modo STA para procurar redes)
    WiFi.mode(rede_wifi_do_esp_ligado() ? WIFI_AP_STA : WIFI_OFF);
}

// =====================================================================
//  4) A TAREFA (roda para sempre no núcleo 0)
// =====================================================================
static void tarefa_enviar_relatorio(void*)
{
    for (;;)  // laço infinito: uma tarefa do FreeRTOS nunca termina
    {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  // dorme aqui até alguém chamar xTaskNotifyGive
        situacao_atual = "Conectando...";
        if (conectar_na_internet())
        {
            bool tudo_certo = true;

            // A) E-mail mudou na página? Grava no banco primeiro.
            if (email_precisa_ir_para_banco)
            {
                situacao_atual = "Gravando e-mail...";
                if (gravar_email_destino_no_banco())
                {
                    email_precisa_ir_para_banco = false;
                    situacao_atual = "E-mail gravado";
                }
                else
                {
                    tudo_certo = false;
                }
            }

            // B) e C) Sessão nova para enviar?
            if (tudo_certo && tem_sessao_para_enviar)
            {
                situacao_atual = "Enviando...";
                char codigo_sessao[40];
                if (gravar_sessao_no_banco(codigo_sessao, sizeof(codigo_sessao)))
                {
                    ultimo_envio_deu_certo = true;  // as tampas já estão no banco
                    if (GATILHO_APPS_SCRIPT_URL[0] == '\0')
                    {
                        situacao_atual = "Gravado (sem gatilho)";
                    }
                    else if (chamar_gatilho_do_email(codigo_sessao))
                    {
                        situacao_atual = "Enviado! Veja o e-mail";
                    }
                    // se o gatilho falhou, a situação já diz "Erro: gatilho"
                }
            }
            tem_sessao_para_enviar = false;
        }
        desconectar_da_internet();
        Serial.printf("[nuvem] %s\n", (const char*)situacao_atual);
        tarefa_esta_ocupada = false;
    }
}

// Acorda a tarefa (se ela estiver livre)
static bool acordar_tarefa()
{
    if (tarefa_de_envio == nullptr || tarefa_esta_ocupada)
    {
        return false;
    }
    if (rede_wifi_internet_nome()[0] == '\0')
    {
        situacao_atual = "Salve o Wi-Fi";  // a página ainda não tem a rede com internet
        return false;
    }
    // Copia o Wi-Fi agora (no núcleo 1), antes de a tarefa usar
    snprintf(wifi_internet_nome, sizeof(wifi_internet_nome), "%s", rede_wifi_internet_nome());
    snprintf(wifi_internet_senha, sizeof(wifi_internet_senha), "%s", rede_wifi_internet_senha());
    tarefa_esta_ocupada = true;
    situacao_atual = "Na fila...";
    xTaskNotifyGive(tarefa_de_envio);  // "acorda!"
    return true;
}

// =====================================================================
//  5) FUNÇÕES QUE O RESTO DO PROGRAMA USA
// =====================================================================
void relatorio_nuvem_iniciar()
{
    if (!RELATORIO_ATIVADO)
    {
        situacao_atual = "Envio desligado";
        return;
    }
    // Se já existe um e-mail escolhido (salvo na memória), manda ele para o banco no
    // próximo envio. Garante que o banco tenha o e-mail mesmo se uma tentativa anterior
    // falhou (sem internet, segredo errado...). rede_iniciar() roda antes, então ele já foi carregado.
    if (rede_email_escolhido()[0] != '\0')
    {
        email_precisa_ir_para_banco = true;
    }
    // Cria a tarefa: nome, tamanho da memória, prioridade 1 (baixa), núcleo 0
    xTaskCreatePinnedToCore(tarefa_enviar_relatorio, "relatorio", RELATORIO_MEMORIA_DA_TAREFA, nullptr, 1,
                            &tarefa_de_envio, 0);
}

bool relatorio_nuvem_enviar_sessao()
{
    if (!RELATORIO_ATIVADO || tarefa_esta_ocupada)
    {
        return false;
    }
    // O último envio deu certo? Então aquelas tampas já estão no banco: passam a "já enviado".
    if (ultimo_envio_deu_certo)
    {
        memcpy(ja_enviado_por_destino, enviando_agora_por_destino, sizeof(ja_enviado_por_destino));
        ja_enviado_tempo_ms = enviando_agora_tempo_ms;
        ultimo_envio_deu_certo = false;
    }

    // Sessão = o que foi separado desde o último envio que deu certo
    uint32_t novas_por_destino[QUANTIDADE_DESTINOS];
    uint32_t total_novas = 0;
    for (int destino = 0; destino < QUANTIDADE_DESTINOS; destino++)
    {
        enviando_agora_por_destino[destino] = contagem_do_destino(destino);
        novas_por_destino[destino] = enviando_agora_por_destino[destino] - ja_enviado_por_destino[destino];
        total_novas += novas_por_destino[destino];
    }
    if (total_novas == 0)
    {
        situacao_atual = "Nada novo";
        return false;
    }
    enviando_agora_tempo_ms = tempo_total_separando_ms();
    const uint32_t tempo_da_sessao_s = (enviando_agora_tempo_ms - ja_enviado_tempo_ms) / 1000;

    // Monta a sessão em JSON. Exemplo do resultado:
    // {"email":"a@b.com","tempo_s":600,"metal":3,"peso_metal_g":6.9,"descartadas":2,
    //  "peso_descartadas_g":4.4,"cores":[{"nome":"Branca","n":10,"peso_g":22.0},...],
    //  "hora":{".sv":"timestamp"}}      <- {".sv":"timestamp"} = o Firebase põe a hora dele
    int escritos = snprintf(
        sessao_em_json, sizeof(sessao_em_json),
        "{\"email\":\"%s\",\"tempo_s\":%lu,\"metal\":%lu,\"peso_metal_g\":%.1f,"
        "\"descartadas\":%lu,\"peso_descartadas_g\":%.1f,\"cores\":[",
        rede_email_escolhido(), (unsigned long)tempo_da_sessao_s, (unsigned long)novas_por_destino[DESTINO_METAL],
        novas_por_destino[DESTINO_METAL] * PESO_MEDIO_TAMPA_METAL_G,
        (unsigned long)novas_por_destino[DESTINO_INDEFINIDA],
        novas_por_destino[DESTINO_INDEFINIDA] * PESO_MEDIO_TAMPA_PLASTICO_G);
    for (int cor = 0; cor < QUANTIDADE_CORES && escritos < (int)sizeof(sessao_em_json); cor++)
    {
        const uint32_t quantidade = novas_por_destino[DESTINO_DA_COR(cor)];
        const char* virgula = (cor > 0) ? "," : "";  // vírgula entre os itens da lista
        escritos += snprintf(sessao_em_json + escritos, sizeof(sessao_em_json) - escritos,
                             "%s{\"nome\":\"%s\",\"n\":%lu,\"peso_g\":%.1f}", virgula,
                             NOME_DO_DESTINO[DESTINO_DA_COR(cor)], (unsigned long)quantidade,
                             quantidade * PESO_MEDIO_TAMPA_PLASTICO_G);
    }
    if (escritos < (int)sizeof(sessao_em_json))
    {
        snprintf(sessao_em_json + escritos, sizeof(sessao_em_json) - escritos, "],\"hora\":{\".sv\":\"timestamp\"}}");
    }

    tem_sessao_para_enviar = true;
    if (!acordar_tarefa())
    {
        tem_sessao_para_enviar = false;
        return false;
    }
    return true;
}

void relatorio_nuvem_avisar_email_mudou()
{
    email_precisa_ir_para_banco = true;  // fica marcado até conseguir gravar
    acordar_tarefa();                    // tenta já; se não der, vai junto no próximo envio
}

void relatorio_nuvem_contagem_foi_zerada()
{
    memset(ja_enviado_por_destino, 0, sizeof(ja_enviado_por_destino));
    memset(enviando_agora_por_destino, 0, sizeof(enviando_agora_por_destino));
    ja_enviado_tempo_ms = 0;
    enviando_agora_tempo_ms = 0;
}

const char* relatorio_nuvem_situacao()
{
    return situacao_atual;
}
