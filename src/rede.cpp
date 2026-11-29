// =====================================================================
//  rede.cpp - Wi-Fi do ESP32 (ponto de acesso) e página de configuração
//  Rede WIFI_NOME / WIFI_SENHA, página em 192.168.4.1 (portal cativo):
//  e-mail do relatório, rede com internet e envio do relatório.
// =====================================================================
#include "projeto.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>

static WebServer servidor(80);
static DNSServer dns;
static Preferences memoria;
static bool ligada = false;
static String mensagem;  // aviso mostrado uma vez no topo da página

// =====================================================================
//  1) LISTA DE E-MAILS (salva na NVS, espaço "rede")
//  O mais recente fica na posição 0. Com a lista cheia, o mais antigo sai.
// =====================================================================
static char emails[EMAILS_MAX][EMAIL_TAM_MAX];
static int n_emails = 0;
static int escolhido = -1;  // índice do e-mail escolhido (-1 = nenhum)

static void chave_email(int i, char* chave)
{
    snprintf(chave, 8, "e%d", i);  // "e0", "e1"...
}

static void emails_carregar()
{
    char chave[8];
    memoria.begin("rede", true);
    n_emails = memoria.getInt("n", 0);
    if (n_emails < 0 || n_emails > EMAILS_MAX)
    {
        n_emails = 0;
    }
    for (int i = 0; i < n_emails; i++)
    {
        chave_email(i, chave);
        memoria.getString(chave, emails[i], EMAIL_TAM_MAX);
    }
    escolhido = memoria.getInt("sel", -1);
    memoria.end();
    if (escolhido >= n_emails)
    {
        escolhido = -1;
    }
}

static void emails_salvar()
{
    char chave[8];
    memoria.begin("rede", false);
    memoria.putInt("n", n_emails);
    for (int i = 0; i < n_emails; i++)
    {
        chave_email(i, chave);
        memoria.putString(chave, emails[i]);
    }
    memoria.putInt("sel", escolhido);
    memoria.end();
}

// =====================================================================
//  1b) WI-FI COM INTERNET (salvo na NVS, espaço "rede", chaves "wn" e "ws")
// =====================================================================
static char inet_nome[33];   // nome da rede (SSID): até 32 letras
static char inet_senha[65];  // senha: até 64 letras

static void internet_carregar()
{
    memoria.begin("rede", true);
    memoria.getString("wn", inet_nome, sizeof(inet_nome));
    memoria.getString("ws", inet_senha, sizeof(inet_senha));
    memoria.end();
}

static void internet_salvar(const String& nome, const String& senha)
{
    strncpy(inet_nome, nome.c_str(), sizeof(inet_nome) - 1);
    strncpy(inet_senha, senha.c_str(), sizeof(inet_senha) - 1);
    memoria.begin("rede", false);
    memoria.putString("wn", inet_nome);
    memoria.putString("ws", inet_senha);
    memoria.end();
}

const char* rede_internet_nome()
{
    return inet_nome;
}

const char* rede_internet_senha()
{
    return inet_senha;
}

const char* rede_email_atual()
{
    return (escolhido >= 0 && escolhido < n_emails) ? emails[escolhido] : "";
}

// Validação simples: tem um @ que não está na ponta, um ponto depois do @,
// e nenhum espaço ou caractere que quebre a página.
static bool email_valido(const String& e)
{
    if (e.length() < 6 || e.length() >= EMAIL_TAM_MAX)
    {
        return false;
    }
    const int arroba = e.indexOf('@');
    if (arroba <= 0 || arroba != e.lastIndexOf('@') || arroba == (int)e.length() - 1)
    {
        return false;
    }
    if (e.indexOf('.', arroba) < arroba + 2 || e.endsWith("."))
    {
        return false;
    }
    for (unsigned i = 0; i < e.length(); i++)
    {
        const char c = e[i];
        if (c <= ' ' || c == '<' || c == '>' || c == '"' || c == '\'' || c == '&')
        {
            return false;
        }
    }
    return true;
}

// Põe o e-mail no topo da lista e escolhe ele (se já existia, só escolhe)
static void email_adicionar(const String& e)
{
    for (int i = 0; i < n_emails; i++)
    {
        if (e.equalsIgnoreCase(emails[i]))
        {
            escolhido = i;
            emails_salvar();
            return;
        }
    }
    if (n_emails == EMAILS_MAX)
    {
        n_emails--;  // lista cheia: descarta o mais antigo (o último)
    }
    for (int i = n_emails; i > 0; i--)
    {
        memcpy(emails[i], emails[i - 1], EMAIL_TAM_MAX);  // empurra todos uma posição
    }
    snprintf(emails[0], EMAIL_TAM_MAX, "%s", e.c_str());
    n_emails++;
    escolhido = 0;
    emails_salvar();
}

static void email_apagar(int i)
{
    if (i < 0 || i >= n_emails)
    {
        return;
    }
    for (int k = i; k < n_emails - 1; k++)
    {
        memcpy(emails[k], emails[k + 1], EMAIL_TAM_MAX);
    }
    n_emails--;
    if (escolhido == i)
    {
        escolhido = -1;  // apagou o escolhido: fica sem nenhum
    }
    else if (escolhido > i)
    {
        escolhido--;  // os de baixo subiram uma posição
    }
    emails_salvar();
}

// =====================================================================
//  2) PÁGINAS
// =====================================================================

// Troca os caracteres especiais do HTML, para um texto nunca "quebrar" a página
static String escapar(const char* s)
{
    String r;
    for (; *s; s++)
    {
        switch (*s)
        {
            case '&':
                r += "&amp;";
                break;
            case '<':
                r += "&lt;";
                break;
            case '>':
                r += "&gt;";
                break;
            case '"':
                r += "&quot;";
                break;
            case '\'':
                r += "&#39;";
                break;
            default:
                r += *s;
        }
    }
    return r;
}

static const char ESTILO[] =
    "<style>body{font-family:sans-serif;max-width:520px;margin:auto;padding:12px;background:#f4f6f8}"
    "h1{font-size:1.4em}h2{font-size:1.1em;margin-top:1.4em}"
    ".caixa{background:#fff;border-radius:8px;padding:12px;box-shadow:0 1px 3px #0002}"
    "label{display:block;margin:8px 0}input[type=email]{width:100%;padding:8px;box-sizing:border-box}"
    "button{padding:8px 14px;margin-top:8px}.apagar{padding:2px 8px;margin-left:8px}"
    ".msg{background:#e3f6e5;padding:8px;border-radius:6px}table{border-collapse:collapse;width:100%}"
    "td,th{border-bottom:1px solid #ddd;padding:6px;text-align:left}td.n{text-align:right}</style>";

static void pagina_inicial()
{
    String h;
    h.reserve(4000);
    h += "<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
         "<meta name='viewport' content='width=device-width,initial-scale=1'><title>Separadora TCC</title>";
    h += ESTILO;
    h += "</head><body><h1>Separadora de tampas</h1>";
    if (mensagem.length())
    {
        h += "<p class='msg'>" + mensagem + "</p>";
        mensagem = "";
    }

    // --- E-mail do relatório ---
    h += "<h2>E-mail do relat&oacute;rio</h2><div class='caixa'><form method='post' action='/email'>";
    if (n_emails == 0)
    {
        h += "<p>Nenhum e-mail salvo ainda.</p>";
    }
    for (int i = 0; i < n_emails; i++)
    {
        h += "<label><input type='radio' name='sel' value='" + String(i) + "'";
        h += (i == escolhido) ? " checked>" : ">";
        h += " " + escapar(emails[i]);
        h += "<button class='apagar' name='apagar' value='" + String(i) +
             "' formnovalidate>apagar</button></label>";
    }
    h += "<label>Novo e-mail:<input type='email' name='novo' maxlength='" + String(EMAIL_TAM_MAX - 1) +
         "' placeholder='nome@exemplo.com'></label>";
    h += "<button type='submit'>Salvar escolha</button></form></div>";

    // --- Relatório atual ---
    const uint32_t total = contagem_total();
    h += "<h2>Relat&oacute;rio atual</h2><div "
         "class='caixa'><table><tr><th>Destino</th><th>Tampas</th><th>%</th></tr>";
    for (int k = 0; k < NUM_DESTINOS; k++)
    {
        const float pct = total ? 100.0f * contagem(k) / total : 0.0f;
        h += "<tr><td>" + escapar(NOMES_DESTINO[k]) + "</td><td class='n'>" + String(contagem(k)) +
             "</td><td class='n'>" + String(pct, 1) + "</td></tr>";
    }
    h += "<tr><th>Total</th><th class='n'>" + String(total) + "</th><th></th></tr></table>";
    h += "<p>Ciclo m&eacute;dio: " + String(ciclo_medio_ms()) + " ms</p>";
    h += "<p><a href='/'>Atualizar</a></p>";
    h += "<form method='post' action='/enviar'><button type='submit'>Enviar dados para a nuvem agora</button>"
         "</form><p>Envio: " + escapar(email_situacao()) + "</p></div>";

    // --- Wi-Fi com internet (lista das redes por perto) ---
    // A busca é "em segundo plano" (não trava a máquina): na 1ª vez a lista
    // ainda está vazia; toque em Atualizar depois de alguns segundos.
    h += "<h2>Wi-Fi com internet</h2><div class='caixa'>";
    h += "<p>Salvo: <b>" + (inet_nome[0] ? escapar(inet_nome) : String("(nenhum)")) + "</b></p>";
    const int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_FAILED)
    {
        WiFi.scanNetworks(true);  // true = não espera
    }
    h += "<form method='post' action='/wifi'><label>Rede:<input name='wn' list='redes' maxlength='32' "
         "placeholder='escolha ou digite'></label><datalist id='redes'>";
    for (int i = 0; i < n; i++)
    {
        h += "<option value='" + escapar(WiFi.SSID(i).c_str()) + "'>";
    }
    h += "</datalist>";
    h += (n == WIFI_SCAN_RUNNING || n == WIFI_SCAN_FAILED) ? "<p><small>Procurando redes... toque em Atualizar.</small></p>"
                                                           : "<p><small><a href='/procurar'>Procurar de novo</a></small></p>";
    h += "<label>Senha:<input type='password' name='ws' maxlength='64'></label>"
         "<button type='submit'>Salvar Wi-Fi</button></form></div></body></html>";
    servidor.send(200, "text/html; charset=utf-8", h);
}

static void voltar_para_inicio()
{
    servidor.sendHeader("Location", "/");
    servidor.send(303);
}

static void tratar_wifi()
{
    String nome = servidor.arg("wn");
    nome.trim();
    if (nome.length() > 0)
    {
        internet_salvar(nome, servidor.arg("ws"));
        mensagem = "Wi-Fi salvo: " + escapar(inet_nome);
    }
    voltar_para_inicio();
}

static void tratar_enviar()
{
    if (email_enviar_relatorio())
    {
        mensagem = "Enviando o relat&oacute;rio... toque em Atualizar.";
    }
    else
    {
        mensagem = String("N&atilde;o enviou: ") + escapar(email_situacao());
    }
    voltar_para_inicio();
}

static void tratar_procurar()
{
    WiFi.scanDelete();
    WiFi.scanNetworks(true);
    voltar_para_inicio();
}

// Recebe o formulário: apagar um e-mail, cadastrar um novo ou escolher um salvo
static void tratar_formulario()
{
    if (servidor.hasArg("apagar"))
    {
        email_apagar(servidor.arg("apagar").toInt());
        mensagem = "E-mail apagado.";
    }
    else
    {
        String novo = servidor.arg("novo");
        novo.trim();
        if (novo.length() > 0)
        {
            if (email_valido(novo))
            {
                email_adicionar(novo);
                mensagem = "Novo e-mail salvo e escolhido.";
            }
            else
            {
                mensagem = "E-mail inv&aacute;lido. Confira e tente de novo.";
            }
        }
        else if (servidor.hasArg("sel"))
        {
            const int i = servidor.arg("sel").toInt();
            if (i >= 0 && i < n_emails)
            {
                escolhido = i;
                emails_salvar();
                mensagem = "E-mail escolhido.";
            }
        }
    }
    // Depois de um POST, manda o navegador abrir a página de novo (evita reenviar o formulário)
    servidor.sendHeader("Location", "/");
    servidor.send(303);
}

// Qualquer outro endereço (testes de internet do celular) vai para a página inicial
static void redirecionar()
{
    servidor.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/");
    servidor.send(302, "text/plain", "");
}

// =====================================================================
//  3) LIGAR, DESLIGAR E LOOP
// =====================================================================
void rede_ligar(bool ligar)
{
    if (ligar == ligada)
    {
        return;
    }
    if (ligar)
    {
        WiFi.mode(WIFI_AP_STA);  // AP = a rede do ESP; STA = para procurar redes e enviar o e-mail
        WiFi.softAP(WIFI_NOME, WIFI_SENHA);
        dns.start(53, "*", WiFi.softAPIP());  // porta 53 = DNS; "*" = qualquer nome
        servidor.begin();
        Serial.printf("Wi-Fi ligado: rede '%s', pagina em http://%s\n", WIFI_NOME,
                      WiFi.softAPIP().toString().c_str());
    }
    else
    {
        dns.stop();
        servidor.stop();
        WiFi.softAPdisconnect(true);
        WiFi.mode(WIFI_OFF);
        Serial.println("Wi-Fi desligado.");
    }
    ligada = ligar;
}

bool rede_ligada()
{
    return ligada;
}

int rede_clientes()
{
    return ligada ? WiFi.softAPgetStationNum() : 0;
}

void rede_iniciar()
{
    emails_carregar();
    internet_carregar();
    servidor.on("/", HTTP_GET, pagina_inicial);
    servidor.on("/email", HTTP_POST, tratar_formulario);
    servidor.on("/wifi", HTTP_POST, tratar_wifi);
    servidor.on("/enviar", HTTP_POST, tratar_enviar);
    servidor.on("/procurar", HTTP_GET, tratar_procurar);
    servidor.onNotFound(redirecionar);
    rede_ligar(WIFI_LIGADO_NO_BOOT != 0);
}

void rede_loop()
{
    if (!ligada)
    {
        return;
    }
    dns.processNextRequest();
    servidor.handleClient();
}
