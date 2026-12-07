// =====================================================================
//  rede.cpp - Wi-Fi do ESP32 e a página de configuração
//
//  O ESP32 cria a própria rede (WIFI_DO_ESP_NOME / WIFI_DO_ESP_SENHA).
//  Conectando o celular nela, a página abre sozinha (portal cativo) ou
//  pelo endereço 192.168.4.1. Na página dá para:
//    - escolher o e-mail que recebe o relatório (vai para o Firebase);
//    - ver a contagem atual e mandar o relatório para a nuvem;
//    - salvar o Wi-Fi com internet que o ESP usa para enviar.
// =====================================================================
#include "projeto.h"
#include <WiFi.h>
#include <WebServer.h>    // servidor de páginas (HTTP)
#include <DNSServer.h>    // faz qualquer endereço digitado abrir a nossa página
#include <Preferences.h>  // memória permanente

static WebServer servidor_web(80);  // porta 80 = porta padrão das páginas
static DNSServer servidor_dns;
static Preferences memoria_permanente;
static bool wifi_do_esp_ligado = false;
static String mensagem_no_topo;  // aviso mostrado uma vez no topo da página

// =====================================================================
//  1) LISTA DE E-MAILS (salva na memória, "pasta" "rede")
//  O mais recente fica na posição 0. Com a lista cheia, o mais antigo sai.
// =====================================================================
static char lista_emails[QUANTIDADE_MAXIMA_EMAILS][TAMANHO_MAXIMO_EMAIL];
static int quantidade_emails = 0;
static int indice_email_escolhido = -1;  // -1 = nenhum escolhido

// Nome de cada e-mail na memória: "e0", "e1"...
static void montar_nome_na_memoria(int indice, char* nome_saida)
{
    snprintf(nome_saida, 8, "e%d", indice);
}

static void emails_carregar_da_memoria()
{
    char nome_na_memoria[8];
    memoria_permanente.begin("rede", true);  // true = só leitura
    quantidade_emails = memoria_permanente.getInt("n", 0);
    if (quantidade_emails < 0 || quantidade_emails > QUANTIDADE_MAXIMA_EMAILS)
    {
        quantidade_emails = 0;  // valor estranho na memória: começa vazio
    }
    for (int i = 0; i < quantidade_emails; i++)
    {
        montar_nome_na_memoria(i, nome_na_memoria);
        memoria_permanente.getString(nome_na_memoria, lista_emails[i], TAMANHO_MAXIMO_EMAIL);
    }
    indice_email_escolhido = memoria_permanente.getInt("sel", -1);
    memoria_permanente.end();
    if (indice_email_escolhido >= quantidade_emails)
    {
        indice_email_escolhido = -1;
    }
}

static void emails_salvar_na_memoria()
{
    char nome_na_memoria[8];
    memoria_permanente.begin("rede", false);
    memoria_permanente.putInt("n", quantidade_emails);
    for (int i = 0; i < quantidade_emails; i++)
    {
        montar_nome_na_memoria(i, nome_na_memoria);
        memoria_permanente.putString(nome_na_memoria, lista_emails[i]);
    }
    memoria_permanente.putInt("sel", indice_email_escolhido);
    memoria_permanente.end();
}

// Escolhe o e-mail da posição 'indice', salva e avisa o relatório para gravar no Firebase
static void escolher_email(int indice)
{
    indice_email_escolhido = indice;
    emails_salvar_na_memoria();
    relatorio_nuvem_avisar_email_mudou();
}

// Para o menu do OLED: percorrer a lista de e-mails salvos e escolher um
int rede_quantidade_emails_salvos()
{
    return quantidade_emails;
}

const char* rede_email_da_lista(int indice)
{
    return (indice >= 0 && indice < quantidade_emails) ? lista_emails[indice] : "";
}

void rede_escolher_email_da_lista(int indice)
{
    if (indice >= 0 && indice < quantidade_emails)
    {
        escolher_email(indice);  // salva na memória e manda para o Firebase
    }
}

int rede_indice_email_escolhido()
{
    return indice_email_escolhido;
}

const char* rede_email_escolhido()
{
    if (indice_email_escolhido >= 0 && indice_email_escolhido < quantidade_emails)
    {
        return lista_emails[indice_email_escolhido];
    }
    return "";
}

// Validação simples: um só @ que não está na ponta, um ponto depois do @
// e nenhum espaço ou caractere que quebre a página ou o JSON.
static bool email_parece_valido(const String& email)
{
    if (email.length() < 6 || email.length() >= TAMANHO_MAXIMO_EMAIL)
    {
        return false;
    }
    const int posicao_arroba = email.indexOf('@');
    const bool arroba_ok = posicao_arroba > 0 && posicao_arroba == email.lastIndexOf('@') &&
                           posicao_arroba != (int)email.length() - 1;
    if (!arroba_ok)
    {
        return false;
    }
    if (email.indexOf('.', posicao_arroba) < posicao_arroba + 2 || email.endsWith("."))
    {
        return false;  // precisa de "algo.algo" depois do @
    }
    for (unsigned i = 0; i < email.length(); i++)
    {
        const char letra = email[i];
        if (letra <= ' ' || letra == '<' || letra == '>' || letra == '"' || letra == '\'' || letra == '&' ||
            letra == '\\')
        {
            return false;
        }
    }
    return true;
}

// Põe o e-mail no topo da lista e escolhe ele (se já existia, só escolhe)
static void email_adicionar(const String& email)
{
    for (int i = 0; i < quantidade_emails; i++)
    {
        if (email.equalsIgnoreCase(lista_emails[i]))
        {
            escolher_email(i);  // já estava na lista
            return;
        }
    }
    if (quantidade_emails == QUANTIDADE_MAXIMA_EMAILS)
    {
        quantidade_emails--;  // lista cheia: descarta o mais antigo (o último)
    }
    for (int i = quantidade_emails; i > 0; i--)
    {
        memcpy(lista_emails[i], lista_emails[i - 1], TAMANHO_MAXIMO_EMAIL);  // empurra todos uma posição
    }
    snprintf(lista_emails[0], TAMANHO_MAXIMO_EMAIL, "%s", email.c_str());
    quantidade_emails++;
    escolher_email(0);
}

static void email_apagar(int indice)
{
    if (indice < 0 || indice >= quantidade_emails)
    {
        return;
    }
    for (int i = indice; i < quantidade_emails - 1; i++)
    {
        memcpy(lista_emails[i], lista_emails[i + 1], TAMANHO_MAXIMO_EMAIL);  // os de baixo sobem
    }
    quantidade_emails--;
    if (indice_email_escolhido == indice)
    {
        indice_email_escolhido = -1;  // apagou o escolhido: fica sem nenhum
    }
    else if (indice_email_escolhido > indice)
    {
        indice_email_escolhido--;  // o escolhido subiu uma posição
    }
    emails_salvar_na_memoria();
}

// =====================================================================
//  2) WI-FI COM INTERNET (salvo na memória, "pasta" "rede")
// =====================================================================
static char wifi_internet_nome[33];   // nome da rede: até 32 letras
static char wifi_internet_senha[65];  // senha: até 64 letras

static void wifi_internet_carregar_da_memoria()
{
    memoria_permanente.begin("rede", true);
    memoria_permanente.getString("wn", wifi_internet_nome, sizeof(wifi_internet_nome));
    memoria_permanente.getString("ws", wifi_internet_senha, sizeof(wifi_internet_senha));
    memoria_permanente.end();
}

static void wifi_internet_salvar(const String& nome, const String& senha)
{
    snprintf(wifi_internet_nome, sizeof(wifi_internet_nome), "%s", nome.c_str());
    snprintf(wifi_internet_senha, sizeof(wifi_internet_senha), "%s", senha.c_str());
    memoria_permanente.begin("rede", false);
    memoria_permanente.putString("wn", wifi_internet_nome);
    memoria_permanente.putString("ws", wifi_internet_senha);
    memoria_permanente.end();
}

const char* rede_wifi_internet_nome()
{
    return wifi_internet_nome;
}

const char* rede_wifi_internet_senha()
{
    return wifi_internet_senha;
}

// =====================================================================
//  3) PÁGINA
// =====================================================================

// Troca os caracteres especiais do HTML, para um texto nunca "quebrar" a página
static String proteger_para_html(const char* texto)
{
    String resultado;
    for (; *texto; texto++)
    {
        switch (*texto)
        {
            case '&':
                resultado += "&amp;";
                break;
            case '<':
                resultado += "&lt;";
                break;
            case '>':
                resultado += "&gt;";
                break;
            case '"':
                resultado += "&quot;";
                break;
            case '\'':
                resultado += "&#39;";
                break;
            default:
                resultado += *texto;
        }
    }
    return resultado;
}

// Aparência da página (CSS)
static const char ESTILO_DA_PAGINA[] =
    "<style>body{font-family:sans-serif;max-width:520px;margin:auto;padding:12px;background:#f4f6f8}"
    "h1{font-size:1.4em}h2{font-size:1.1em;margin-top:1.4em}"
    ".caixa{background:#fff;border-radius:8px;padding:12px;box-shadow:0 1px 3px #0002}"
    "label{display:block;margin:8px 0}input[type=email]{width:100%;padding:8px;box-sizing:border-box}"
    "button{padding:8px 14px;margin-top:8px}.apagar{padding:2px 8px;margin-left:8px}"
    ".msg{background:#e3f6e5;padding:8px;border-radius:6px}table{border-collapse:collapse;width:100%}"
    "td,th{border-bottom:1px solid #ddd;padding:6px;text-align:left}td.n{text-align:right}</style>";

static void mostrar_pagina_inicial()
{
    String html;
    html.reserve(4000);  // reserva memória de uma vez (mais rápido que ir aumentando)
    html += "<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'><title>Separadora TCC</title>";
    html += ESTILO_DA_PAGINA;
    html += "</head><body><h1>Separadora de tampas</h1>";
    if (mensagem_no_topo.length())
    {
        html += "<p class='msg'>" + mensagem_no_topo + "</p>";
        mensagem_no_topo = "";  // mostra uma vez só
    }

    // --- Caixa 1: e-mail do relatório ---
    html += "<h2>E-mail que recebe o relat&oacute;rio</h2><div class='caixa'><form method='post' action='/email'>";
    if (quantidade_emails == 0)
    {
        html += "<p>Nenhum e-mail salvo ainda.</p>";
    }
    for (int i = 0; i < quantidade_emails; i++)
    {
        html += "<label><input type='radio' name='sel' value='" + String(i) + "'";
        html += (i == indice_email_escolhido) ? " checked>" : ">";
        html += " " + proteger_para_html(lista_emails[i]);
        html += "<button class='apagar' name='apagar' value='" + String(i) + "' formnovalidate>apagar</button></label>";
    }
    html += "<label>Novo e-mail:<input type='email' name='novo' maxlength='" + String(TAMANHO_MAXIMO_EMAIL - 1) +
            "' placeholder='nome@exemplo.com'></label>";
    html += "<button type='submit'>Salvar escolha</button></form>";
    html += "<p><small>O e-mail escolhido &eacute; gravado no banco de dados (Firebase).</small></p></div>";

    // --- Caixa 2: contagem atual e botão de envio ---
    const uint32_t total = contagem_total();
    html += "<h2>Contagem atual</h2><div class='caixa'><table><tr><th>Destino</th><th>Tampas</th><th>%</th></tr>";
    for (int destino = 0; destino < QUANTIDADE_DESTINOS; destino++)
    {
        const float porcentagem = total ? 100.0f * contagem_do_destino(destino) / total : 0.0f;
        html += "<tr><td>" + proteger_para_html(NOME_DO_DESTINO[destino]) + "</td><td class='n'>" +
                String(contagem_do_destino(destino)) + "</td><td class='n'>" + String(porcentagem, 1) + "</td></tr>";
    }
    html += "<tr><th>Total</th><th class='n'>" + String(total) + "</th><th></th></tr></table>";
    html += "<p>Ciclo m&eacute;dio: " + String(tempo_medio_do_ciclo_ms()) + " ms</p>";
    html += "<p><a href='/'>Atualizar</a></p>";
    html += "<form method='post' action='/enviar'><button type='submit'>Enviar relat&oacute;rio agora</button></form>";
    html += "<p>Situa&ccedil;&atilde;o: " + proteger_para_html(relatorio_nuvem_situacao()) + "</p></div>";

    // --- Caixa 3: Wi-Fi com internet ---
    // A busca de redes roda "em segundo plano" (não trava a máquina): na 1ª vez
    // a lista ainda está vazia; toque em Atualizar depois de alguns segundos.
    html += "<h2>Wi-Fi com internet</h2><div class='caixa'>";
    html += "<p>Salvo: <b>" + (wifi_internet_nome[0] ? proteger_para_html(wifi_internet_nome) : String("(nenhum)")) +
            "</b></p>";
    const int redes_encontradas = WiFi.scanComplete();
    if (redes_encontradas == WIFI_SCAN_FAILED)
    {
        WiFi.scanNetworks(true);  // true = começa a procurar e não espera
    }
    html += "<form method='post' action='/wifi'><label>Rede:<input name='wn' list='redes' maxlength='32' "
            "placeholder='escolha ou digite'></label><datalist id='redes'>";
    for (int i = 0; i < redes_encontradas; i++)
    {
        html += "<option value='" + proteger_para_html(WiFi.SSID(i).c_str()) + "'>";
    }
    html += "</datalist>";
    const bool ainda_procurando = (redes_encontradas == WIFI_SCAN_RUNNING || redes_encontradas == WIFI_SCAN_FAILED);
    html += ainda_procurando ? "<p><small>Procurando redes... toque em Atualizar.</small></p>"
                             : "<p><small><a href='/procurar'>Procurar de novo</a></small></p>";
    html += "<label>Senha:<input type='password' name='ws' maxlength='64'></label>"
            "<button type='submit'>Salvar Wi-Fi</button></form></div></body></html>";
    servidor_web.send(200, "text/html; charset=utf-8", html);
}

// Depois de receber um formulário, manda o navegador voltar para a página inicial
// (código 303). Assim, atualizar a página não reenvia o formulário.
static void voltar_para_pagina_inicial()
{
    servidor_web.sendHeader("Location", "/");
    servidor_web.send(303);
}

static void receber_formulario_wifi()
{
    String nome = servidor_web.arg("wn");
    nome.trim();  // tira espaços das pontas
    if (nome.length() > 0)
    {
        wifi_internet_salvar(nome, servidor_web.arg("ws"));
        mensagem_no_topo = "Wi-Fi salvo: " + proteger_para_html(wifi_internet_nome);
    }
    voltar_para_pagina_inicial();
}

static void receber_pedido_de_envio()
{
    if (relatorio_nuvem_enviar_sessao())
    {
        mensagem_no_topo = "Enviando o relat&oacute;rio... toque em Atualizar.";
    }
    else
    {
        mensagem_no_topo = String("N&atilde;o enviou: ") + proteger_para_html(relatorio_nuvem_situacao());
    }
    voltar_para_pagina_inicial();
}

static void receber_pedido_procurar_redes()
{
    WiFi.scanDelete();         // apaga a lista antiga
    WiFi.scanNetworks(true);   // procura de novo, sem esperar
    voltar_para_pagina_inicial();
}

// Formulário do e-mail: apagar um, cadastrar um novo ou escolher um da lista
static void receber_formulario_email()
{
    if (servidor_web.hasArg("apagar"))
    {
        email_apagar(servidor_web.arg("apagar").toInt());
        mensagem_no_topo = "E-mail apagado.";
    }
    else
    {
        String email_novo = servidor_web.arg("novo");
        email_novo.trim();
        if (email_novo.length() > 0)
        {
            if (email_parece_valido(email_novo))
            {
                email_adicionar(email_novo);
                mensagem_no_topo = "Novo e-mail salvo e escolhido.";
            }
            else
            {
                mensagem_no_topo = "E-mail inv&aacute;lido. Confira e tente de novo.";
            }
        }
        else if (servidor_web.hasArg("sel"))
        {
            const int indice = servidor_web.arg("sel").toInt();
            if (indice >= 0 && indice < quantidade_emails)
            {
                escolher_email(indice);
                mensagem_no_topo = "E-mail escolhido.";
            }
        }
    }
    voltar_para_pagina_inicial();
}

// Qualquer outro endereço (o celular testando a internet, por exemplo) vai para a nossa página
static void redirecionar_para_pagina()
{
    servidor_web.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/");
    servidor_web.send(302, "text/plain", "");
}

// =====================================================================
//  4) LIGAR, DESLIGAR E LOOP
// =====================================================================
void rede_ligar_wifi_do_esp(bool ligar)
{
    if (ligar == wifi_do_esp_ligado)
    {
        return;  // já está do jeito pedido
    }
    if (ligar)
    {
        WiFi.mode(WIFI_AP_STA);  // AP = rede do ESP; STA = para procurar redes e enviar o relatório
        WiFi.softAP(WIFI_DO_ESP_NOME, WIFI_DO_ESP_SENHA);
        servidor_dns.start(53, "*", WiFi.softAPIP());  // porta 53 = DNS; "*" = qualquer nome vai para o ESP
        servidor_web.begin();
        Serial.printf("Wi-Fi do ESP ligado: rede '%s', pagina em http://%s\n", WIFI_DO_ESP_NOME,
                      WiFi.softAPIP().toString().c_str());
    }
    else
    {
        servidor_dns.stop();
        servidor_web.stop();
        WiFi.softAPdisconnect(true);
        WiFi.mode(WIFI_OFF);
        Serial.println("Wi-Fi do ESP desligado.");
    }
    wifi_do_esp_ligado = ligar;
}

bool rede_wifi_do_esp_ligado()
{
    return wifi_do_esp_ligado;
}

int rede_aparelhos_conectados()
{
    return wifi_do_esp_ligado ? WiFi.softAPgetStationNum() : 0;
}

void rede_iniciar()
{
    emails_carregar_da_memoria();
    wifi_internet_carregar_da_memoria();
    // Diz ao servidor qual função responde cada endereço
    servidor_web.on("/", HTTP_GET, mostrar_pagina_inicial);
    servidor_web.on("/email", HTTP_POST, receber_formulario_email);
    servidor_web.on("/wifi", HTTP_POST, receber_formulario_wifi);
    servidor_web.on("/enviar", HTTP_POST, receber_pedido_de_envio);
    servidor_web.on("/procurar", HTTP_GET, receber_pedido_procurar_redes);
    servidor_web.onNotFound(redirecionar_para_pagina);
    rede_ligar_wifi_do_esp(WIFI_DO_ESP_LIGA_NO_BOOT != 0);
}

void rede_loop()
{
    if (!wifi_do_esp_ligado)
    {
        return;
    }
    servidor_dns.processNextRequest();  // responde pedidos de DNS
    servidor_web.handleClient();        // responde pedidos de página
}
