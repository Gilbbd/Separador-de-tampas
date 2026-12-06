// =====================================================================
//  bancada.cpp - comandos de teste digitados no Serial Monitor (115200)
//  Digite "ajuda" para ver a lista. Testes que ficam rodando param com
//  qualquer tecla.
// =====================================================================
#include "projeto.h"
#include <Wire.h>

// ---------------------------------------------------------------------
//  Ajudantes
// ---------------------------------------------------------------------

// Alguém digitou alguma tecla? Se sim, joga fora o que foi digitado e devolve true.
static bool alguma_tecla_apertada()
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

static const char* sim_ou_nao(bool valor)
{
    return valor ? "SIM" : "nao";
}

// Recusa comandos que movem algo durante a emergência ou com a separação rodando
static bool comando_bloqueado()
{
    maquina_loop();  // atualiza a leitura da emergência
    if (maquina_em_emergencia())
    {
        Serial.println("  RECUSADO: parada de emergencia acionada. Libere o botao.");
        return true;
    }
    if (separacao_esta_rodando())
    {
        Serial.println("  RECUSADO: a separacao esta rodando (use 'sep 0').");
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------
//  Comandos
// ---------------------------------------------------------------------
static void comando_ajuda()
{
    Serial.println("\n=========== COMANDOS DE BANCADA ===========\n"
                   " i2c                 procura os dispositivos no I2C\n"
                   " in                  mostra as entradas sempre que mudam (tecla sai)\n"
                   " as [n]              le o sensor de cor n vezes\n"
                   " led 0|1             LED de iluminacao\n"
                   " ganho 0..10         ganho do sensor de cor (7 = 64x)\n"
                   " tampa               mede a tampa sob o sensor e mostra a decisao\n"
                   " servo c us          servo do canal c (0..9) em us (500..2500)\n"
                   " servo c off         solta o servo do canal c\n"
                   " mm x                esteira anda x milimetros (negativo = volta)\n"
                   " volta [n]           rolo gira n voltas (para medir com a regua)\n"
                   " raio r              raio do rolo em mm (ex.: raio 17.5) e salva\n"
                   " vel v               velocidade dos testes da esteira (micropassos/s)\n"
                   " en 0|1              motor da esteira: 1 = energizado, 0 = solto\n"
                   " vib c %             vibracao c (1 ou 2) com a potencia dada\n"
                   " sep 1|0             inicia ou para a separacao (linhas CSV aparecem aqui)\n"
                   " rel                 relatorio no Serial\n"
                   " enviar              envia o relatorio para a nuvem\n"
                   " parar               para tudo\n"
                   " status              mostra a configuracao atual\n"
                   "===========================================");
}

static void comando_i2c()
{
    Serial.println("Procurando no I2C (SDA=21, SCL=22):");
    int encontrados = 0;
    for (uint8_t endereco = 1; endereco < 127; endereco++)
    {
        Wire.beginTransmission(endereco);
        if (Wire.endTransmission() != 0)
        {
            continue;  // ninguém neste endereço
        }
        const char* nome = "desconhecido";
        if (endereco == ENDERECO_I2C_SENSOR_COR)
        {
            nome = "AS7341 (sensor de cor)";
        }
        else if (endereco == ENDERECO_I2C_SERVOS)
        {
            nome = "PCA9685 (servos)";
        }
        else if (endereco == ENDERECO_I2C_OLED)
        {
            nome = "SSD1306 (display)";
        }
        else if (endereco == 0x70)
        {
            nome = "PCA9685 (endereco geral, normal)";
        }
        Serial.printf("  0x%02X  %s\n", endereco, nome);
        encontrados++;
    }
    Serial.printf("%d encontrado(s). Esperado: 0x39, 0x3C, 0x40 e 0x70.\n", encontrados);
}

static void imprimir_entradas()
{
    Serial.printf("indutivo=%s | emergencia=%s | IR1=%d IR2=%d IR3=%d IR4=%d (1=tampa) | encoder CLK=%d DT=%d botao=%d\n",
                  sensor_indutivo_leitura_unica() ? "METAL" : "-----",
                  botao_emergencia_leitura_unica() ? "PARAR" : "ok", sensor_ir_ve_tampa(1), sensor_ir_ve_tampa(2),
                  sensor_ir_ve_tampa(3), sensor_ir_ve_tampa(4), encoder_pino_clk(), encoder_pino_dt(),
                  encoder_botao_apertado());
}

static void comando_entradas()
{
    Serial.println("Monitorando (imprime so quando algo muda; qualquer tecla sai).");
    imprimir_entradas();
    const int pinos_vigiados[] = {PINO_SENSOR_INDUTIVO, PINO_BOTAO_EMERGENCIA, PINO_SENSOR_IR_1,
                                  PINO_SENSOR_IR_2,     PINO_SENSOR_IR_3,      PINO_SENSOR_IR_4,
                                  PINO_ENCODER_CLK,     PINO_ENCODER_DT,       PINO_ENCODER_BOTAO};
    uint32_t estado_anterior = 0xFFFFFFFF;
    while (!alguma_tecla_apertada())
    {
        // Junta os 9 pinos num número só (um bit por pino): se o número mudou, algum pino mudou
        uint32_t estado_agora = 0;
        for (uint8_t i = 0; i < 9; i++)
        {
            estado_agora |= (uint32_t)digitalRead(pinos_vigiados[i]) << i;
        }
        if (estado_agora != estado_anterior)
        {
            if (estado_anterior != 0xFFFFFFFF)
            {
                imprimir_entradas();
            }
            estado_anterior = estado_agora;
        }
        maquina_loop();  // a emergência continua valendo
        delay(5);
    }
    Serial.println("Fim do monitoramento.");
}

static void comando_ler_sensor_cor(int quantidade_leituras)
{
    if (!sensor_cor_esta_pronto())
    {
        Serial.println("  ERRO: AS7341 nao responde em 0x39. Rode 'i2c'.");
        return;
    }
    if (quantidade_leituras < 1)
    {
        quantidade_leituras = 1;
    }
    Serial.printf("AS7341: ganho %.1fx, integracao %.1f ms, LED %s\n", sensor_cor_ganho_multiplicador(),
                  sensor_cor_tempo_integracao_ms(), led_iluminacao_esta_ligado() ? "ligado" : "DESLIGADO (use 'led 1')");
    Serial.println("   F1(415)  F2(445)  F3(480)  F4(515)  F5(555)  F6(590)  F7(630)  F8(680)   CLEAR     NIR");
    for (int numero = 0; numero < quantidade_leituras && !alguma_tecla_apertada(); numero++)
    {
        LeituraSensorCor leitura;
        if (!sensor_cor_fazer_leitura(leitura))
        {
            Serial.println("  FALHA na leitura.");
            continue;
        }
        for (uint8_t canal = 0; canal < 8; canal++)
        {
            Serial.printf("  %7u", leitura.canais_f1_a_f8[canal]);
        }
        Serial.printf("  %7u %7u%s\n", leitura.canal_clear, leitura.canal_infravermelho,
                      leitura.saturou ? "  <- SATURADO: diminua o ganho" : "");
    }
}

static void comando_medir_tampa()
{
    ResultadoDaTampa resultado;
    classificar_tampa_sob_sensor(resultado);
    if (!resultado.leitura_ok)
    {
        Serial.println("  Falha na leitura do sensor de cor.");
        return;
    }
    Serial.printf("  Destino: %s (%s) | metal: %s | brilho B = %.1f%s\n", NOME_DO_DESTINO[resultado.destino],
                  texto_do_motivo(resultado.decisao.motivo), sim_ou_nao(resultado.tem_metal),
                  resultado.medida.brilho_total, resultado.medida.saturou ? " SATURADO" : "");
    for (int cor = 0; cor < QUANTIDADE_CORES; cor++)
    {
        if (resultado.distancia_ate_cada_cor[cor] < 0)
        {
            Serial.printf("  %-9s nao calibrada\n", NOME_DO_DESTINO[DESTINO_DA_COR(cor)]);
        }
        else
        {
            Serial.printf("  %-9s D = %.2f\n", NOME_DO_DESTINO[DESTINO_DA_COR(cor)], resultado.distancia_ate_cada_cor[cor]);
        }
    }
}

static void comando_servo(const char* texto_canal, const char* texto_valor)
{
    if (comando_bloqueado() || !servos_estao_prontos())
    {
        Serial.println("  (PCA9685 nao responde ou comando bloqueado)");
        return;
    }
    const int canal = atoi(texto_canal);
    if (canal < 0 || canal >= QUANTIDADE_CANAIS_SERVO)
    {
        Serial.printf("  Canal invalido (0..%d).\n", QUANTIDADE_CANAIS_SERVO - 1);
        return;
    }
    if (strcmp(texto_valor, "off") == 0)
    {
        servo_soltar(canal);
        Serial.printf("  Servo %d solto.\n", canal);
        return;
    }
    servo_mover_para_pulso(canal, (uint16_t)constrain(atoi(texto_valor), 0, 3000));
    Serial.printf("  Servo %d -> %d us\n", canal, servo_pulso_atual(canal));
}

// Move a esteira e espera terminar, vigiando a emergência e o teclado
static void mover_esteira_e_esperar(int32_t micropassos)
{
    if (comando_bloqueado())
    {
        return;
    }
    if (!esteira_andar_micropassos(micropassos))
    {
        Serial.println("  Movimento recusado (valor zero ou motor nao iniciado).");
        return;
    }
    Serial.printf("  Movendo %ld micropassos (%.1f mm)... qualquer tecla para.\n", (long)micropassos,
                  micropassos_para_milimetros(micropassos));
    const uint32_t inicio_ms = millis();
    while (esteira_esta_andando())
    {
        maquina_loop();
        if (maquina_em_emergencia())
        {
            return;
        }
        if (alguma_tecla_apertada())
        {
            esteira_parar_com_rampa();
            Serial.println("  Parando com rampa...");
        }
        delay(2);
    }
    Serial.printf("  Terminou em %lu ms.\n", (unsigned long)(millis() - inicio_ms));
}

static void comando_status()
{
    Serial.println("\n---------------- STATUS ----------------");
    Serial.printf("Emergencia: %s | separacao: %s\n", botao_emergencia_leitura_unica() ? "ACIONADA" : "liberada",
                  separacao_texto_do_estado());
    Serial.printf("PCA9685: %s | AS7341: %s | LED: %s | Wi-Fi do ESP: %s (%d conectados)\n",
                  sim_ou_nao(servos_estao_prontos()), sim_ou_nao(sensor_cor_esta_pronto()),
                  led_iluminacao_esta_ligado() ? "ligado" : "apagado", rede_wifi_do_esp_ligado() ? "ligado" : "desligado",
                  rede_aparelhos_conectados());
    Serial.printf("Rolo: raio %.1f mm | 1 volta = %.1f mm | %.4f mm por micropasso\n",
                  ajustes.raio_rolo_decimos_mm / 10.0f, 2.0f * PI * ajustes.raio_rolo_decimos_mm / 10.0f,
                  milimetros_por_micropasso());
    Serial.printf("Ajustes: T=%.1f | %ld mm/s | vibracao %ld %% | IR1->leitor %ld mm | leitor->fim %ld mm\n",
                  ajustes.limiar_cor_T_vezes_10 / 10.0f, (long)ajustes.velocidade_esteira_mm_s,
                  (long)ajustes.potencia_vibracao_percentual, (long)ajustes.distancia_ir1_ate_leitor_mm,
                  (long)ajustes.distancia_leitor_ate_fim_mm);
    for (int destino = 0; destino < QUANTIDADE_DESVIADORES; destino++)
    {
        Serial.printf("  %-8s: servo canal %ld | %4ld mm | repouso %ld us | desvio %ld us | cor calibrada: %s\n",
                      NOME_DO_DESTINO[destino], (long)ajustes.canal_servo_do_destino[destino],
                      (long)ajustes.distancia_leitor_ate_desviador_mm[destino],
                      (long)ajustes.pulso_servo_repouso_us[destino], (long)ajustes.pulso_servo_desvio_us[destino],
                      destino == DESTINO_METAL ? "-" : sim_ou_nao(cor_esta_calibrada(destino - 1)));
    }
    Serial.printf("E-mail: %s | Wi-Fi internet: %s | envio: %s\n",
                  rede_email_escolhido()[0] ? rede_email_escolhido() : "(nenhum)",
                  rede_wifi_internet_nome()[0] ? rede_wifi_internet_nome() : "(nenhum)", relatorio_nuvem_situacao());
    Serial.println("----------------------------------------");
}

// ---------------------------------------------------------------------
//  Interpretador: separa a linha em palavras e chama o comando certo
// ---------------------------------------------------------------------
static void executar_comando(char* linha)
{
    // strtok corta a linha nos espaços: "servo 3 1500" -> "servo", "3", "1500"
    char* palavras[3] = {nullptr, nullptr, nullptr};
    int quantidade_palavras = 0;
    for (char* palavra = strtok(linha, " \t"); palavra != nullptr && quantidade_palavras < 3;
         palavra = strtok(nullptr, " \t"))
    {
        palavras[quantidade_palavras++] = palavra;
    }
    if (quantidade_palavras == 0)
    {
        return;
    }
    for (char* letra = palavras[0]; *letra; letra++)
    {
        *letra = (char)tolower((unsigned char)*letra);  // aceita maiúsculas também
    }
    const char* comando = palavras[0];
    const bool tem_1_argumento = quantidade_palavras > 1;
    const bool tem_2_argumentos = quantidade_palavras > 2;

    if (!strcmp(comando, "ajuda") || !strcmp(comando, "?"))
    {
        comando_ajuda();
    }
    else if (!strcmp(comando, "i2c"))
    {
        comando_i2c();
    }
    else if (!strcmp(comando, "in"))
    {
        comando_entradas();
    }
    else if (!strcmp(comando, "as"))
    {
        comando_ler_sensor_cor(tem_1_argumento ? atoi(palavras[1]) : 1);
    }
    else if (!strcmp(comando, "led") && tem_1_argumento)
    {
        led_iluminacao_ligar(atoi(palavras[1]) != 0);
        Serial.printf("  LED %s\n", led_iluminacao_esta_ligado() ? "ligado" : "apagado");
    }
    else if (!strcmp(comando, "ganho") && tem_1_argumento && sensor_cor_definir_ganho((uint8_t)atoi(palavras[1])))
    {
        Serial.printf("  Ganho = %.1fx\n", sensor_cor_ganho_multiplicador());
    }
    else if (!strcmp(comando, "tampa"))
    {
        comando_medir_tampa();
    }
    else if (!strcmp(comando, "servo") && tem_2_argumentos)
    {
        comando_servo(palavras[1], palavras[2]);
    }
    else if (!strcmp(comando, "mm") && tem_1_argumento)
    {
        mover_esteira_e_esperar(milimetros_para_micropassos(atof(palavras[1])));
    }
    else if (!strcmp(comando, "volta"))
    {
        const int voltas = tem_1_argumento ? atoi(palavras[1]) : 1;
        Serial.printf("  Esperado: %.1f mm de esteira.\n", voltas * 2.0f * PI * ajustes.raio_rolo_decimos_mm / 10.0f);
        mover_esteira_e_esperar((int32_t)voltas * MICROPASSOS_POR_VOLTA_DO_ROLO);
    }
    else if (!strcmp(comando, "raio") && tem_1_argumento)
    {
        const int32_t raio_decimos = (int32_t)lroundf(atof(palavras[1]) * 10.0f);  // 17.5 mm -> 175
        ajustes.raio_rolo_decimos_mm = constrain(raio_decimos, RAIO_ROLO_MINIMO_DECIMOS_MM, RAIO_ROLO_MAXIMO_DECIMOS_MM);
        ajustes_salvar_na_memoria();
        Serial.printf("  Raio = %.1f mm (salvo)\n", ajustes.raio_rolo_decimos_mm / 10.0f);
    }
    else if (!strcmp(comando, "vel") && tem_1_argumento && atol(palavras[1]) > 0)
    {
        esteira_definir_velocidade(atol(palavras[1]));
        Serial.printf("  Velocidade = %lu micropassos/s\n", (unsigned long)esteira_velocidade_atual());
    }
    else if (!strcmp(comando, "en") && tem_1_argumento)
    {
        const bool energizar = atoi(palavras[1]) != 0;
        if (energizar && comando_bloqueado())
        {
            return;
        }
        esteira_energizar_motor(energizar);
        Serial.printf("  Motor %s\n", energizar ? "energizado" : "solto");
    }
    else if (!strcmp(comando, "vib") && tem_2_argumentos)
    {
        if (!comando_bloqueado())
        {
            const uint8_t numero_motor = (uint8_t)atoi(palavras[1]);
            vibracao_definir_potencia(numero_motor, (uint8_t)constrain(atoi(palavras[2]), 0, 100));
            Serial.printf("  Vibracao %d = %u %%\n", numero_motor, vibracao_potencia_atual(numero_motor));
        }
    }
    else if (!strcmp(comando, "sep") && tem_1_argumento)
    {
        if (atoi(palavras[1]) != 0)
        {
            separacao_iniciar();
        }
        else
        {
            separacao_parar();
        }
        Serial.printf("  Separacao: %s\n", separacao_texto_do_estado());
    }
    else if (!strcmp(comando, "rel"))
    {
        relatorio_imprimir_no_serial();
    }
    else if (!strcmp(comando, "enviar"))
    {
        const bool pediu = relatorio_nuvem_enviar_sessao();
        Serial.printf("  %s (%s)\n", pediu ? "Envio pedido, acompanhe as linhas [nuvem]" : "Nao enviou",
                      relatorio_nuvem_situacao());
    }
    else if (!strcmp(comando, "parar"))
    {
        maquina_parar_tudo();
        Serial.println("  Tudo parado.");
    }
    else if (!strcmp(comando, "status"))
    {
        comando_status();
    }
    else
    {
        Serial.printf("  Comando desconhecido ou incompleto: '%s'. Digite 'ajuda'.\n", comando);
    }
}

// ---------------------------------------------------------------------
//  Leitura do teclado sem travar o loop: junta letra por letra até o Enter
// ---------------------------------------------------------------------
void bancada_iniciar()
{
    Serial.println("\n\n=== TCC - Maquina separadora de tampas (Gabriel e Laura) ===");
    Serial.printf("PCA9685 %s | AS7341 %s | cores calibradas: ", sim_ou_nao(servos_estao_prontos()),
                  sim_ou_nao(sensor_cor_esta_pronto()));
    for (int cor = 0; cor < QUANTIDADE_CORES; cor++)
    {
        if (cor_esta_calibrada(cor))
        {
            Serial.printf("%s ", NOME_DO_DESTINO[DESTINO_DA_COR(cor)]);
        }
    }
    Serial.println("\nDigite 'ajuda' para ver os comandos de teste.");
    Serial.print("> ");
}

void bancada_loop()
{
    static char linha_digitada[64];
    static uint8_t letras_digitadas = 0;

    while (Serial.available() > 0)
    {
        const char letra = (char)Serial.read();
        if (letra == '\r' || letra == '\n')
        {
            // Enter: executa a linha (se tiver algo)
            if (letras_digitadas > 0)
            {
                linha_digitada[letras_digitadas] = '\0';  // marca o fim do texto
                letras_digitadas = 0;
                Serial.println();
                executar_comando(linha_digitada);
                Serial.print("> ");
            }
        }
        else if (letra == 8 || letra == 127)
        {
            if (letras_digitadas > 0)
            {
                letras_digitadas--;  // backspace apaga a última letra
            }
        }
        else if (letras_digitadas < sizeof(linha_digitada) - 1 && letra >= 32)
        {
            linha_digitada[letras_digitadas++] = letra;  // letra comum: guarda
        }
    }
}
