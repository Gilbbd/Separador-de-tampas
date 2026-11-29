// =====================================================================
//  bancada.cpp - comandos de teste pelo Serial Monitor (115200)
//  "ajuda" mostra a lista. Comandos contínuos param com qualquer tecla.
// =====================================================================
#include "projeto.h"
#include <Wire.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

using namespace cormath;

// ---------------------------------------------------------------------
//  Utilitários
// ---------------------------------------------------------------------

// Há uma tecla esperando? Se houver, descarta tudo e devolve true (interrompe testes)
static bool tecla_para_interromper()
{
    if (Serial.available() <= 0)
    {
        return false;
    }
    while (Serial.available() > 0)
    {
        Serial.read();
    }
    return true;
}

static const char* sim_nao(bool v)
{
    return v ? "SIM" : "nao";
}

// Recusa comandos que movem algo durante a emergência ou com a separação rodando
static bool bloqueado()
{
    maquina_loop();  // atualiza a emergência
    if (maquina_em_emergencia())
    {
        Serial.println("  RECUSADO: parada de emergencia acionada. Libere o botao.");
        return true;
    }
    if (separacao_rodando())
    {
        Serial.println("  RECUSADO: a separacao esta rodando (use 'sep 0').");
        return true;
    }
    return false;
}

static bool sensor_ok()
{
    if (sensor_cor_pronto())
    {
        return true;
    }
    Serial.println("  ERRO: AS7341 nao responde em 0x39. Rode 'i2c' e confira SDA/SCL/alimentacao.");
    return false;
}

static bool servos_ok()
{
    if (servos_prontos())
    {
        return true;
    }
    Serial.println("  ERRO: PCA9685 nao responde em 0x40. Rode 'i2c' e confira VCC, GND, SDA e SCL.");
    return false;
}

// ---------------------------------------------------------------------
//  Comandos
// ---------------------------------------------------------------------
static void cmd_ajuda()
{
    Serial.println("\n=========== COMANDOS DE BANCADA ===========\n"
                   " i2c [khz]            varredura do barramento I2C (opcional: muda o clock)\n"
                   " in                   monitora as entradas (indutivo, IR, emergencia, encoder)\n"
                   " ind                  indutivo com debounce (5 leituras seguidas)\n"
                   " as [n]               le o AS7341 n vezes (padrao 1)\n"
                   " led 0|1              LED de iluminacao do AS7341\n"
                   " ganho 0..10          ganho do AS7341 (0=0,5x 1=1x ... 7=64x ... 10=512x)\n"
                   " tampa                mede a tampa sob o sensor e mostra a decisao\n"
                   " servo c us           servo do canal c (0..9) em us (500..2500); ex.: servo 0 1500\n"
                   " servo c +n | -n      ajuste fino relativo; ex.: servo 0 +20\n"
                   " servo c off          solta o servo;  servo todos off\n"
                   " varre c [min] [max]  vai e volta devagar entre min e max us (padrao 1000..2000)\n"
                   " pca [c]              le os registradores do PCA9685 (diagnostico)\n"
                   " passos n | mm x      esteira: n micropassos ou x milimetros (negativo = volta)\n"
                   " vel hz | acel v      velocidade (micropassos/s) e aceleracao da esteira\n"
                   " en 0|1               driver da esteira: 1 = habilita, 0 = solta o motor\n"
                   " teste [n] [us] [d]   DIAGNOSTICO: n pulsos de STEP sem a biblioteca. Reinicie depois.\n"
                   " vib c %  | vibf c hz vibracao c (1 ou 2): potencia e frequencia do PWM\n"
                   " dc %     | dcf hz    motor CC (GPIO32): potencia e frequencia\n"
                   " sep 1|0              inicia ou para a separacao (CSV sai aqui no Serial)\n"
                   " rel                  relatorio (contagem por destino)\n"
                   " email                envia a sessao para a nuvem (nucleo 0)\n"
                   " parar                para tudo\n"
                   " status               configuracao atual\n"
                   " mat                  autoteste da matematica da cor no ESP32\n"
                   "===========================================");
}

static void cmd_i2c(long khz)
{
    if (khz >= 10 && khz <= 1000)
    {
        Wire.setClock((uint32_t)khz * 1000UL);
        Serial.printf("Clock do I2C = %ld kHz\n", khz);
    }
    Serial.println("Varredura I2C (SDA=21, SCL=22):");
    int achados = 0;
    for (uint8_t endereco = 1; endereco < 127; endereco++)
    {
        Wire.beginTransmission(endereco);
        if (Wire.endTransmission() != 0)
        {
            continue;
        }
        const char* nome = "desconhecido";
        if (endereco == I2C_ADDR_AS7341)
        {
            nome = "AS7341 (cor)";
        }
        else if (endereco == I2C_ADDR_PCA9685)
        {
            nome = "PCA9685 (servos)";
        }
        else if (endereco == I2C_ADDR_OLED)
        {
            nome = "SSD1306 (OLED)";
        }
        else if (endereco == 0x70)
        {
            nome = "PCA9685 (all-call)";
        }
        Serial.printf("  0x%02X  %s\n", endereco, nome);
        achados++;
    }
    Serial.printf("%d dispositivo(s). Esperado: 0x39, 0x3C, 0x40 (+ 0x70 do PCA9685).\n", achados);
}

static void imprimir_entradas()
{
    Serial.printf("indutivo(34)=%d %s | emerg(39)=%d %s | IR1=%d IR2=%d IR3=%d IR4=%d (1=tampa) | enc CLK=%d "
                  "DT=%d SW=%d\n",
                  digitalRead(PIN_INDUTIVO), indutivo_bruto() ? "METAL" : "-----",
                  digitalRead(PIN_EMERGENCIA), emergencia_ativa() ? "PARAR" : "ok", ir_presente(1),
                  ir_presente(2), ir_presente(3), ir_presente(4), encoder_clk(), encoder_dt(),
                  encoder_sw_apertado());
}

static void cmd_in()
{
    Serial.println("Monitorando (imprime so quando algo muda; qualquer tecla sai).");
    imprimir_entradas();
    const int pinos[] = {PIN_INDUTIVO, PIN_EMERGENCIA, PIN_IR1,    PIN_IR2,   PIN_IR3,
                         PIN_IR4,      PIN_ENC_CLK,    PIN_ENC_DT, PIN_ENC_SW};
    uint32_t anterior = 0xFFFFFFFF;
    while (!tecla_para_interromper())
    {
        // Junta os 9 pinos num número só: se o número mudou, algum pino mudou
        uint32_t estado = 0;
        for (uint8_t i = 0; i < 9; i++)
        {
            estado |= (uint32_t)digitalRead(pinos[i]) << i;
        }
        if (estado != anterior)
        {
            if (anterior != 0xFFFFFFFF)
            {
                imprimir_entradas();
            }
            anterior = estado;
        }
        maquina_loop();  // a emergência continua valendo
        delay(5);
    }
    Serial.println("Fim do monitoramento.");
}

static void cmd_as(int n)
{
    if (!sensor_ok())
    {
        return;
    }
    if (n < 1)
    {
        n = 1;
    }
    Serial.printf("AS7341: ganho %.1fx, integracao %.1f ms por medicao, LED %s\n", sensor_cor_ganho_x(),
                  sensor_cor_tint_ms(), led_iluminacao_ligado() ? "ligado" : "DESLIGADO (use 'led 1')");
    Serial.println(
        "   F1(415)  F2(445)  F3(480)  F4(515)  F5(555)  F6(590)  F7(630)  F8(680)   CLEAR     NIR");
    for (int k = 0; k < n && !tecla_para_interromper(); k++)
    {
        LeituraCrua L;
        if (!sensor_cor_ler(L))
        {
            Serial.println("  FALHA na leitura (tempo esgotado ou sem resposta).");
            continue;
        }
        for (uint8_t i = 0; i < 8; i++)
        {
            Serial.printf("  %7u", L.f[i]);
        }
        Serial.printf("  %7u %7u%s\n", L.clear, L.nir, L.saturada ? "  <- SATURADO: reduza o ganho" : "");
    }
}

static void cmd_tampa()
{
    if (!sensor_ok())
    {
        return;
    }
    Resultado r;
    classificar_tampa(r);
    if (!r.leitura_ok)
    {
        Serial.println("  Falha na leitura.");
        return;
    }
    Serial.printf("  Destino: %s (%s) | metal: %s | B = %.1f%s\n", NOMES_DESTINO[r.destino],
                  motivo_texto(r.decisao.motivo), sim_nao(r.metal), r.medida.B,
                  r.medida.saturada ? " SATURADO" : "");
    Serial.print("  z = ");
    for (int k = 0; k < NUM_COMP; k++)
    {
        Serial.printf("%.4f ", r.medida.z[k]);
    }
    Serial.println();
    for (int c = 0; c < NUM_CORES; c++)
    {
        if (r.dist[c] < 0)
        {
            Serial.printf("  %-9s nao calibrada\n", NOMES_DESTINO[DESTINO_DA_COR(c)]);
        }
        else
        {
            Serial.printf("  %-9s D = %.2f\n", NOMES_DESTINO[DESTINO_DA_COR(c)], r.dist[c]);
        }
    }
}

static void cmd_servo(char** t, int n)
{
    if (bloqueado() || !servos_ok())
    {
        return;
    }
    if (n >= 3 && strcmp(t[1], "todos") == 0 && strcmp(t[2], "off") == 0)
    {
        servos_desligar_todos();
        Serial.println("  Todos os servos soltos.");
        return;
    }
    if (n < 3)
    {
        Serial.println("  Uso: servo <canal 0..9> <us | +n | -n | off>");
        return;
    }
    const int canal = atoi(t[1]);
    if (canal < 0 || canal >= SERVOS_QTD)
    {
        Serial.printf("  Canal invalido (0..%d).\n", SERVOS_QTD - 1);
        return;
    }
    if (strcmp(t[2], "off") == 0)
    {
        servo_desligar(canal);
        Serial.printf("  Servo %d solto (sem pulso).\n", canal);
        return;
    }
    int alvo;
    if (t[2][0] == '+' || t[2][0] == '-')
    {
        const int base = servo_us_atual(canal) >= 0 ? servo_us_atual(canal) : SERVO_US_CENTRO;
        alvo = base + atoi(t[2]);  // relativo ao pulso atual
    }
    else
    {
        alvo = atoi(t[2]);
    }
    if (alvo < SERVO_US_MIN || alvo > SERVO_US_MAX)
    {
        Serial.printf("  Limitado: %d us esta fora de %d..%d.\n", alvo, SERVO_US_MIN, SERVO_US_MAX);
    }
    servo_escrever_us(canal, (uint16_t)(alvo < 0 ? 0 : alvo));
    Serial.printf("  Servo %d -> %d us\n", canal, servo_us_atual(canal));
}

// Varredura lenta: o servo vai e volta entre dois valores (10 us a cada 15 ms) até uma tecla.
// Serve para ver o curso do servo e achar os limites mecânicos.
static void cmd_varre(char** t, int n)
{
    if (bloqueado() || !servos_ok())
    {
        return;
    }
    if (n < 2)
    {
        Serial.println("  Uso: varre <canal 0..9> [min_us] [max_us]   (padrao 1000..2000)");
        return;
    }
    const int canal = atoi(t[1]);
    if (canal < 0 || canal >= SERVOS_QTD)
    {
        Serial.printf("  Canal invalido (0..%d).\n", SERVOS_QTD - 1);
        return;
    }
    const int minimo = constrain(n > 2 ? atoi(t[2]) : 1000, SERVO_US_MIN, SERVO_US_MAX);
    const int maximo = constrain(n > 3 ? atoi(t[3]) : 2000, SERVO_US_MIN, SERVO_US_MAX);
    if (minimo >= maximo)
    {
        Serial.println("  O minimo precisa ser menor que o maximo.");
        return;
    }
    Serial.printf("  Varrendo o servo %d entre %d e %d us. Qualquer tecla para.\n", canal, minimo, maximo);
    int us = minimo;
    int sentido = 1;
    while (!tecla_para_interromper())
    {
        maquina_loop();
        if (maquina_em_emergencia())
        {
            return;
        }
        servo_escrever_us(canal, (uint16_t)us);
        delay(15);
        us += sentido * 10;
        if (us >= maximo)
        {
            us = maximo;
            sentido = -1;
        }
        else if (us <= minimo)
        {
            us = minimo;
            sentido = 1;
        }
    }
    servo_escrever_us(canal, (uint16_t)((minimo + maximo) / 2));
    Serial.printf("  Parou no meio (%d us).\n", servo_us_atual(canal));
}

// Move a esteira e espera terminar, vigiando a emergência e o teclado
static void mover_e_esperar(int32_t micropassos)
{
    if (bloqueado())
    {
        return;
    }
    if (!esteira_mover_micropassos(micropassos))
    {
        Serial.println("  Movimento recusado (valor zero ou motor nao iniciado).");
        return;
    }
    Serial.printf("  Movendo %ld micropassos (%.2f mm)... qualquer tecla para.\n", (long)micropassos,
                  micropassos_para_mm(micropassos));
    const uint32_t inicio = millis();
    while (esteira_em_movimento())
    {
        maquina_loop();
        if (maquina_em_emergencia())
        {
            return;
        }
        if (tecla_para_interromper())
        {
            esteira_parar_suave();
            Serial.println("  Parando com rampa...");
        }
        delay(2);
    }
    Serial.printf("  Concluido em %lu ms. Posicao: %ld micropassos.\n", (unsigned long)(millis() - inicio),
                  (long)esteira_posicao());
}

static void cmd_teste(char** t, int n)
{
    if (bloqueado())
    {
        return;
    }
    const uint32_t pulsos = constrain(n > 1 ? atol(t[1]) : 800, 1, 6400);
    const uint32_t meio_us = constrain(n > 2 ? atol(t[2]) : 800, 100, 1000000);
    const bool sentido = (n > 3) ? (atoi(t[3]) != 0) : true;
    Serial.printf("  TESTE MANUAL: %lu pulsos, %lu us por meio periodo (%lu Hz), DIR=%d, EN=LOW.\n",
                  (unsigned long)pulsos, (unsigned long)meio_us, (unsigned long)(500000UL / meio_us),
                  sentido);
    Serial.println("  Em 1/8, 1600 pulsos = 1 volta (em passo inteiro, 200 = 1 volta).");
    esteira_teste_manual(pulsos, sentido, meio_us);
    Serial.println("  Fim. EN voltou para HIGH. REINICIE a placa antes de usar 'passos' de novo.");
}

static void cmd_status()
{
    Serial.println("\n---------------- STATUS ----------------");
    Serial.printf("Emergencia: %s | separacao: %s\n", emergencia_ativa() ? "ACIONADA" : "liberada",
                  separacao_estado_texto());
    Serial.printf("PCA9685: %s | AS7341: %s | LED: %s | Wi-Fi: %s (%d conectados)\n",
                  sim_nao(servos_prontos()), sim_nao(sensor_cor_pronto()),
                  led_iluminacao_ligado() ? "ligado" : "apagado", rede_ligada() ? "ligado" : "desligado",
                  rede_clientes());
    Serial.printf("AS7341: ATIME=%d ASTEP=%d ganho=%.1fx integracao=%.1f ms\n", SENSOR_ATIME, SENSOR_ASTEP,
                  sensor_cor_ganho_x(), sensor_cor_tint_ms());
    Serial.printf(
        "Esteira: %d passos/volta x 1/%d | %.4f mm/micropasso | vel %lu /s | acel %lu /s2 | pos %ld\n",
        PASSOS_POR_VOLTA, MICROPASSO, mm_por_micropasso(), (unsigned long)esteira_velocidade(),
        (unsigned long)esteira_aceleracao(), (long)esteira_posicao());
    Serial.printf("Ajustes: T=%.1f | %ld mm/s | vibracao %ld %% | IR1->leitor %ld mm | fim %ld mm\n",
                  ajustes.limiar_t_x10 / 10.0f, (long)ajustes.vel_mm_s, (long)ajustes.vib_pct,
                  (long)ajustes.ir_leitor_mm, (long)ajustes.fim_mm);
    for (int k = 0; k < NUM_DESVIADORES; k++)
    {
        Serial.printf(
            "  desviador %d (%-8s): servo no canal %ld | %4ld mm | repouso %ld us | desvio %ld us | cor %s\n",
            k, NOMES_DESTINO[k], (long)ajustes.servo_canal[k], (long)ajustes.dist_mm[k],
            (long)ajustes.us_repouso[k], (long)ajustes.us_desvio[k],
            k == DEST_METAL ? "-" : sim_nao(cor_calibrada(k - 1)));
    }
    Serial.printf("Vibracao 1: %u %% @ %lu Hz | Vibracao 2: %u %% @ %lu Hz | Motor CC: %u %% @ %lu Hz\n",
                  vibracao_percentual(1), (unsigned long)vibracao_freq(1), vibracao_percentual(2),
                  (unsigned long)vibracao_freq(2), motor_cc_percentual(), (unsigned long)motor_cc_freq());
    Serial.printf("E-mail do relatorio: %s\n", rede_email_atual()[0] ? rede_email_atual() : "(nenhum)");
    Serial.println("----------------------------------------");
}

// Autoteste da matemática da cor no próprio ESP32 (mesmas contas dos testes do PC)
static void cmd_mat()
{
    int falhas = 0;
    const float m3 = mediana3(100, 102, 250);
    Serial.printf("  mediana3(100,102,250) = %.1f (esperado 102.0)\n", m3);
    if (m3 != 102.0f)
    {
        falhas++;
    }

    const float I[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    float z[NUM_COMP];
    const bool ok = calcular_z(I, z);
    Serial.printf("  z: p1=%.5f (esperado 0.02778)  lnB=%.4f (esperado 3.5835)\n", z[0], z[8]);
    if (!ok || fabsf(z[0] - 1.0f / 36.0f) > 1e-5f || fabsf(z[8] - logf(36.0f)) > 1e-4f)
    {
        falhas++;
    }

    Modelo a, b;
    for (int k = 0; k < NUM_COMP; k++)
    {
        a.mu[k] = b.mu[k] = 0;
        a.sigma[k] = b.sigma[k] = 1;
    }
    a.valido = b.valido = true;
    a.n = b.n = 10;
    a.mu[0] = 2;
    b.mu[0] = -3;
    const Modelo ms[2] = {a, b};
    const float zero[NUM_COMP] = {};
    const Decisao r = decidir(ms, 2, zero, 6.0f, 1.5f);
    Serial.printf("  decidir: D=%.1f e %.1f -> cor %d motivo %d (esperado cor 0, motivo 0)\n", r.d_min,
                  r.d_segunda, r.cor, r.motivo);
    if (r.cor != 0 || r.motivo != DEC_OK)
    {
        falhas++;
    }
    Serial.println(falhas == 0 ? "  AUTOTESTE OK" : "  AUTOTESTE COM FALHAS!");
}

// ---------------------------------------------------------------------
//  Interpretador: separa a linha em palavras e chama o comando
// ---------------------------------------------------------------------
static void executar(char* linha)
{
    char* t[4] = {NULL, NULL, NULL, NULL};
    int n = 0;
    for (char* p = strtok(linha, " \t"); p != NULL && n < 4; p = strtok(NULL, " \t"))
    {
        t[n++] = p;
    }
    if (n == 0)
    {
        return;
    }
    for (char* c = t[0]; *c; c++)
    {
        *c = (char)tolower((unsigned char)*c);
    }
    const char* cmd = t[0];

    if (!strcmp(cmd, "ajuda") || !strcmp(cmd, "?") || !strcmp(cmd, "help"))
    {
        cmd_ajuda();
    }
    else if (!strcmp(cmd, "i2c"))
    {
        cmd_i2c(n > 1 ? atol(t[1]) : 0);
    }
    else if (!strcmp(cmd, "in"))
    {
        cmd_in();
    }
    else if (!strcmp(cmd, "ind"))
    {
        Serial.printf("Indutivo bruto: %s | confirmado (%d leituras): %s\n",
                      indutivo_bruto() ? "METAL" : "sem metal", INDUTIVO_LEITURAS,
                      metal_confirmado() ? "METAL" : "sem metal");
    }
    else if (!strcmp(cmd, "as"))
    {
        cmd_as(n > 1 ? atoi(t[1]) : 1);
    }
    else if (!strcmp(cmd, "led") && n > 1)
    {
        led_iluminacao(atoi(t[1]) != 0);
        Serial.printf("  LED %s\n", led_iluminacao_ligado() ? "ligado" : "apagado");
    }
    else if (!strcmp(cmd, "ganho") && n > 1 && sensor_cor_definir_ganho((uint8_t)atoi(t[1])))
    {
        Serial.printf("  Ganho = %.1fx\n", sensor_cor_ganho_x());
    }
    else if (!strcmp(cmd, "tampa"))
    {
        cmd_tampa();
    }
    else if (!strcmp(cmd, "servo"))
    {
        cmd_servo(t, n);
    }
    else if (!strcmp(cmd, "varre"))
    {
        cmd_varre(t, n);
    }
    else if (!strcmp(cmd, "pca") && servos_ok())
    {
        const int canal = n > 1 ? atoi(t[1]) : 0;
        if (canal >= 0 && canal < SERVOS_QTD)
        {
            servos_diagnostico((uint8_t)canal);
        }
    }
    else if (!strcmp(cmd, "passos") && n > 1)
    {
        mover_e_esperar(atol(t[1]));
    }
    else if (!strcmp(cmd, "mm") && n > 1)
    {
        mover_e_esperar(mm_para_micropassos(atof(t[1])));
    }
    else if (!strcmp(cmd, "vel") && n > 1 && atol(t[1]) > 0)
    {
        esteira_definir_velocidade(atol(t[1]));
        Serial.printf("  vel = %lu /s\n", (unsigned long)esteira_velocidade());
    }
    else if (!strcmp(cmd, "acel") && n > 1 && atol(t[1]) > 0)
    {
        esteira_definir_aceleracao(atol(t[1]));
        Serial.printf("  acel = %lu /s2\n", (unsigned long)esteira_aceleracao());
    }
    else if (!strcmp(cmd, "en") && n > 1)
    {
        if (atoi(t[1]) != 0 && bloqueado())
        {
            return;
        }
        esteira_habilitar(atoi(t[1]) != 0);
        Serial.printf("  Driver %s (pino EN = %d)\n", atoi(t[1]) ? "habilitado" : "desabilitado",
                      digitalRead(PIN_EN));
    }
    else if (!strcmp(cmd, "teste"))
    {
        cmd_teste(t, n);
    }
    else if (!strcmp(cmd, "vib") && n > 2)
    {
        if (!bloqueado() && vibracao_definir(atoi(t[1]), constrain(atoi(t[2]), 0, 100)))
        {
            Serial.printf("  Vibracao %d = %u %%\n", atoi(t[1]), vibracao_percentual(atoi(t[1])));
        }
    }
    else if (!strcmp(cmd, "vibf") && n > 2 && vibracao_definir_freq(atoi(t[1]), atol(t[2])))
    {
        Serial.printf("  Vibracao %d @ %lu Hz\n", atoi(t[1]), (unsigned long)vibracao_freq(atoi(t[1])));
    }
    else if (!strcmp(cmd, "dc") && n > 1)
    {
        if (!bloqueado())
        {
            motor_cc_definir(constrain(atoi(t[1]), 0, 100));
            Serial.printf("  Motor CC = %u %%\n", motor_cc_percentual());
        }
    }
    else if (!strcmp(cmd, "dcf") && n > 1)
    {
        motor_cc_definir_freq(atol(t[1]));
        Serial.printf("  Motor CC @ %lu Hz\n", (unsigned long)motor_cc_freq());
    }
    else if (!strcmp(cmd, "sep") && n > 1)
    {
        if (atoi(t[1]) != 0)
        {
            separacao_iniciar();
        }
        else
        {
            separacao_parar();
        }
        Serial.printf("  Separacao: %s\n", separacao_estado_texto());
    }
    else if (!strcmp(cmd, "rel"))
    {
        relatorio_imprimir();
    }
    else if (!strcmp(cmd, "email"))
    {
        Serial.println(email_enviar_relatorio() ? "  Envio pedido (acompanhe as linhas [email])."
                                                : "  Nao enviou: ja enviando ou sem e-mail escolhido.");
    }
    else if (!strcmp(cmd, "parar"))
    {
        maquina_parar_tudo();
        Serial.println("  Tudo parado.");
    }
    else if (!strcmp(cmd, "status"))
    {
        cmd_status();
    }
    else if (!strcmp(cmd, "mat"))
    {
        cmd_mat();
    }
    else
    {
        Serial.printf("  Comando desconhecido ou incompleto: '%s'. Digite 'ajuda'.\n", cmd);
    }
}

// ---------------------------------------------------------------------
//  Entrada de linhas (sem travar o loop: junta letra por letra até o Enter)
// ---------------------------------------------------------------------
void bancada_iniciar()
{
    Serial.println("\n\n=== TCC - Maquina separadora de tampas (Gil e Laura) ===");
    Serial.printf("PCA9685 %s | AS7341 %s | cores calibradas: ", sim_nao(servos_presente()),
                  sim_nao(sensor_cor_presente()));
    for (int c = 0; c < NUM_CORES; c++)
    {
        if (cor_calibrada(c))
        {
            Serial.printf("%s ", NOMES_DESTINO[DESTINO_DA_COR(c)]);
        }
    }
    Serial.println("\nDigite 'ajuda' para ver os comandos de teste.");
    Serial.print("> ");
}

void bancada_loop()
{
    static char buffer[64];
    static uint8_t tamanho = 0;

    while (Serial.available() > 0)
    {
        const char c = (char)Serial.read();
        if (c == '\r' || c == '\n')
        {
            if (tamanho > 0)
            {
                buffer[tamanho] = '\0';
                tamanho = 0;
                Serial.println();
                executar(buffer);
                Serial.print("> ");
            }
        }
        else if (c == 8 || c == 127)
        {
            if (tamanho > 0)
            {
                tamanho--;  // backspace
            }
        }
        else if (tamanho < sizeof(buffer) - 1 && c >= 32)
        {
            buffer[tamanho++] = c;
        }
    }
}
