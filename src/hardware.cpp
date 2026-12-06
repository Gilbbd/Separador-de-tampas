// =====================================================================
//  hardware.cpp - conversa com as peças da máquina
//  Aqui só se liga, desliga, lê e escreve. Quem DECIDE o que fazer é o
//  maquina.cpp. Seções:
//    1) estado seguro e início      4) servos (PCA9685)
//    2) PWM dos motores e LED       5) esteira (motor de passo + TB6600)
//    3) entradas (sensores/botões)  6) sensor de cor AS7341
// =====================================================================
#include "projeto.h"
#include <Wire.h>                     // comunicação I2C
#include <Adafruit_PWMServoDriver.h>  // placa dos servos PCA9685
#include <Adafruit_AS7341.h>          // sensor de cor
#include <FastAccelStepper.h>         // gera os pulsos do motor de passo por hardware

// =====================================================================
//  Dados das três saídas PWM
// =====================================================================
struct SaidaPwm
{
    uint8_t pino;                 // pino do ESP32
    uint8_t canal_ledc;           // canal do periférico de PWM (LEDC) do ESP32
    uint8_t potencia_percentual;  // potência atual (0 a 100 %)
};

// Índice 0 = vibração 1, índice 1 = vibração 2, índice 2 = motor CC reserva
static SaidaPwm saidas_pwm[3] = {
    {PINO_PWM_VIBRACAO_1, CANAL_LEDC_VIBRACAO_1, 0},
    {PINO_PWM_VIBRACAO_2, CANAL_LEDC_VIBRACAO_2, 0},
    {PINO_PWM_MOTOR_CC_RESERVA, CANAL_LEDC_MOTOR_CC, 0},
};
static const uint8_t INDICE_MOTOR_CC = 2;
static bool led_esta_ligado = false;

// Declaradas aqui porque o hardware_iniciar() (lá em cima) chama elas (definidas mais abaixo)
static bool esteira_iniciar();
static bool servos_iniciar();
static bool sensor_cor_iniciar();

// =====================================================================
//  1) ESTADO SEGURO E INÍCIO
// =====================================================================
void hardware_colocar_em_estado_seguro()
{
    // A ordem importa: primeiro o que pode machucar ou estragar se ligar sozinho.
    pinMode(PINO_MOTOR_PASSO_HABILITA, OUTPUT);
    digitalWrite(PINO_MOTOR_PASSO_HABILITA, HIGH);  // HIGH = TB6600 desabilitado (motor solto)
    pinMode(PINO_MOTOR_PASSO_PULSO, OUTPUT);
    digitalWrite(PINO_MOTOR_PASSO_PULSO, LOW);      // nenhum pulso
    pinMode(PINO_MOTOR_PASSO_DIRECAO, OUTPUT);
    digitalWrite(PINO_MOTOR_PASSO_DIRECAO, LOW);
    for (uint8_t i = 0; i < 3; i++)
    {
        pinMode(saidas_pwm[i].pino, OUTPUT);
        digitalWrite(saidas_pwm[i].pino, LOW);      // vibração e motor CC desligados
    }
    pinMode(PINO_LED_ILUMINACAO, OUTPUT);
    digitalWrite(PINO_LED_ILUMINACAO, !NIVEL_PARA_LIGAR_LED);  // LED apagado
    led_esta_ligado = false;
}

// Converte 0..100 % para o valor do PWM de 10 bits (0..1023)
static uint32_t percentual_para_valor_pwm(uint8_t potencia_percentual)
{
    const uint32_t valor_maximo = (1UL << PWM_RESOLUCAO_BITS) - 1;  // 2^10 - 1 = 1023
    if (potencia_percentual >= 100)
    {
        return valor_maximo;
    }
    return (valor_maximo * potencia_percentual) / 100;
}

// Manda a potência guardada na saída para o periférico de PWM
static void aplicar_potencia(SaidaPwm& saida)
{
    ledcWrite(saida.canal_ledc, percentual_para_valor_pwm(saida.potencia_percentual));
}

void hardware_iniciar()
{
    // --- Entradas ---
    // Os pinos 34, 35, 36 e 39 não têm pull-up interno: usam o resistor da placa.
    pinMode(PINO_SENSOR_INDUTIVO, INPUT);
    pinMode(PINO_SENSOR_IR_1, INPUT);
    pinMode(PINO_SENSOR_IR_2, INPUT);
    pinMode(PINO_BOTAO_EMERGENCIA, INPUT);
    // Os outros podem usar o pull-up interno do ESP32
    pinMode(PINO_SENSOR_IR_3, INPUT_PULLUP);
    pinMode(PINO_SENSOR_IR_4, INPUT_PULLUP);
    pinMode(PINO_ENCODER_CLK, INPUT_PULLUP);
    pinMode(PINO_ENCODER_DT, INPUT_PULLUP);
    pinMode(PINO_ENCODER_BOTAO, INPUT_PULLUP);

    // --- PWM: configura cada canal (frequência e resolução), liga ao pino e começa em 0 % ---
    for (uint8_t i = 0; i < 3; i++)
    {
        ledcSetup(saidas_pwm[i].canal_ledc, PWM_FREQUENCIA_HZ, PWM_RESOLUCAO_BITS);
        ledcAttachPin(saidas_pwm[i].pino, saidas_pwm[i].canal_ledc);
        aplicar_potencia(saidas_pwm[i]);
    }

    // --- Esteira, servos e sensor de cor (cada um avisa no Serial se não responder) ---
    if (!esteira_iniciar())
    {
        Serial.println("ERRO: o gerador de pulsos da esteira nao iniciou!");
    }
    esteira_parar_imediatamente();  // garante o motor solto depois que a biblioteca assumiu os pinos
    if (!servos_iniciar())
    {
        Serial.println("AVISO: placa dos servos (PCA9685) nao respondeu no endereco 0x40.");
    }
    if (!sensor_cor_iniciar())
    {
        Serial.println("AVISO: sensor de cor (AS7341) nao respondeu no endereco 0x39.");
    }
}

// =====================================================================
//  2) PWM DOS MOTORES E LED
// =====================================================================
void vibracao_definir_potencia(uint8_t numero_motor, uint8_t potencia_percentual)
{
    if (numero_motor < 1 || numero_motor > 2)
    {
        return;  // só existem os motores de vibração 1 e 2
    }
    SaidaPwm& saida = saidas_pwm[numero_motor - 1];  // motor 1 -> índice 0, motor 2 -> índice 1
    saida.potencia_percentual = (potencia_percentual > 100) ? 100 : potencia_percentual;
    aplicar_potencia(saida);
}

uint8_t vibracao_potencia_atual(uint8_t numero_motor)
{
    if (numero_motor < 1 || numero_motor > 2)
    {
        return 0;
    }
    return saidas_pwm[numero_motor - 1].potencia_percentual;
}

void motor_cc_definir_potencia(uint8_t potencia_percentual)
{
    saidas_pwm[INDICE_MOTOR_CC].potencia_percentual = (potencia_percentual > 100) ? 100 : potencia_percentual;
    aplicar_potencia(saidas_pwm[INDICE_MOTOR_CC]);
}

uint8_t motor_cc_potencia_atual()
{
    return saidas_pwm[INDICE_MOTOR_CC].potencia_percentual;
}

void desligar_todas_saidas_pwm()
{
    for (uint8_t i = 0; i < 3; i++)
    {
        saidas_pwm[i].potencia_percentual = 0;
        aplicar_potencia(saidas_pwm[i]);
    }
}

void led_iluminacao_ligar(bool ligar)
{
    led_esta_ligado = ligar;
    digitalWrite(PINO_LED_ILUMINACAO, ligar ? NIVEL_PARA_LIGAR_LED : !NIVEL_PARA_LIGAR_LED);
}

bool led_iluminacao_esta_ligado()
{
    return led_esta_ligado;
}

// =====================================================================
//  3) ENTRADAS
// =====================================================================
static const uint8_t PINOS_DOS_SENSORES_IR[QUANTIDADE_SENSORES_IR] = {PINO_SENSOR_IR_1, PINO_SENSOR_IR_2,
                                                                     PINO_SENSOR_IR_3, PINO_SENSOR_IR_4};

bool sensor_indutivo_leitura_unica()
{
    return digitalRead(PINO_SENSOR_INDUTIVO) == NIVEL_QUANDO_TEM_METAL;
}

// Só confirma metal se TODAS as leituras seguidas disserem "metal".
// Isso filtra os picos de ruído elétrico do motor de passo e dos servos.
bool sensor_indutivo_confirma_metal()
{
    for (uint8_t leitura = 0; leitura < INDUTIVO_LEITURAS_PARA_CONFIRMAR; leitura++)
    {
        if (!sensor_indutivo_leitura_unica())
        {
            return false;  // uma leitura sem metal já basta para dizer "não é metal"
        }
        const bool falta_alguma_leitura = (leitura + 1 < INDUTIVO_LEITURAS_PARA_CONFIRMAR);
        if (falta_alguma_leitura)
        {
            delay(INDUTIVO_INTERVALO_ENTRE_LEITURAS_MS);
        }
    }
    return true;
}

bool sensor_ir_ve_tampa(uint8_t numero_sensor)
{
    if (numero_sensor < 1 || numero_sensor > QUANTIDADE_SENSORES_IR)
    {
        return false;
    }
    return digitalRead(PINOS_DOS_SENSORES_IR[numero_sensor - 1]) == NIVEL_QUANDO_IR_VE_TAMPA;
}

bool botao_emergencia_leitura_unica()
{
    return digitalRead(PINO_BOTAO_EMERGENCIA) == NIVEL_QUANDO_EMERGENCIA;
}

// Emergência com TRAVA: dispara no mesmo instante em que o botão é apertado,
// mas só libera depois de ficar solto por um tempo (evita "piscar" com mau contato).
bool botao_emergencia_ativo()
{
    // "static" dentro da função = a variável guarda o valor entre uma chamada e outra
    static bool emergencia_travada = false;
    static uint32_t ultimo_momento_apertado_ms = 0;
    if (botao_emergencia_leitura_unica())
    {
        emergencia_travada = true;
        ultimo_momento_apertado_ms = millis();
    }
    else if (emergencia_travada && (millis() - ultimo_momento_apertado_ms) >= EMERGENCIA_TEMPO_PARA_LIBERAR_MS)
    {
        emergencia_travada = false;  // ficou solto tempo suficiente: libera
    }
    return emergencia_travada;
}

bool encoder_pino_clk()
{
    return digitalRead(PINO_ENCODER_CLK);
}

bool encoder_pino_dt()
{
    return digitalRead(PINO_ENCODER_DT);
}

bool encoder_botao_apertado()
{
    return digitalRead(PINO_ENCODER_BOTAO) == LOW;  // botão liga o pino ao GND
}

// =====================================================================
//  4) SERVOS (placa PCA9685 no I2C)
//  Ao ligar, os servos NÃO recebem pulso: ficam soltos até o primeiro comando.
// =====================================================================
static Adafruit_PWMServoDriver placa_servos(ENDERECO_I2C_SERVOS);
static bool placa_servos_respondeu = false;
static int pulso_atual_de_cada_canal[QUANTIDADE_CANAIS_SERVO];  // -1 = solto

// Pergunta no I2C se existe alguém naquele endereço
static bool dispositivo_responde_no_i2c(uint8_t endereco)
{
    Wire.beginTransmission(endereco);
    return Wire.endTransmission() == 0;  // 0 = alguém respondeu
}

static bool servos_iniciar()
{
    for (uint8_t canal = 0; canal < QUANTIDADE_CANAIS_SERVO; canal++)
    {
        pulso_atual_de_cada_canal[canal] = -1;
    }
    placa_servos_respondeu = dispositivo_responde_no_i2c(ENDERECO_I2C_SERVOS);
    if (!placa_servos_respondeu)
    {
        return false;
    }
    placa_servos.begin();                                      // reinicia o chip: todas as saídas desligadas
    placa_servos.setOscillatorFrequency(PCA9685_OSCILADOR_HZ); // corrige o relógio interno do chip
    placa_servos.setPWMFreq(SERVO_FREQUENCIA_HZ);              // 50 Hz, a frequência dos servos
    return true;
}

// A placa pode ter sido ligada depois do ESP: tenta de novo na hora de usar
bool servos_estao_prontos()
{
    return placa_servos_respondeu || servos_iniciar();
}

bool servo_mover_para_pulso(uint8_t canal, uint16_t pulso_us)
{
    if (!placa_servos_respondeu || canal >= QUANTIDADE_CANAIS_SERVO)
    {
        return false;
    }
    // Limita o pulso para não forçar o servo além do curso
    if (pulso_us < SERVO_PULSO_MINIMO_US)
    {
        pulso_us = SERVO_PULSO_MINIMO_US;
    }
    if (pulso_us > SERVO_PULSO_MAXIMO_US)
    {
        pulso_us = SERVO_PULSO_MAXIMO_US;
    }
    placa_servos.writeMicroseconds(canal, pulso_us);
    pulso_atual_de_cada_canal[canal] = pulso_us;
    return true;
}

void servo_soltar(uint8_t canal)
{
    if (!placa_servos_respondeu || canal >= QUANTIDADE_CANAIS_SERVO)
    {
        return;
    }
    placa_servos.setPWM(canal, 0, 4096);  // valor especial "sempre desligado": sem pulso
    pulso_atual_de_cada_canal[canal] = -1;
}

void servo_soltar_todos()
{
    for (uint8_t canal = 0; canal < QUANTIDADE_CANAIS_SERVO; canal++)
    {
        servo_soltar(canal);
    }
}

int servo_pulso_atual(uint8_t canal)
{
    return (canal < QUANTIDADE_CANAIS_SERVO) ? pulso_atual_de_cada_canal[canal] : -1;
}

// =====================================================================
//  5) ESTEIRA (motor NEMA 17 + driver TB6600)
//  A biblioteca FastAccelStepper usa um periférico do ESP32 para gerar os
//  pulsos sozinho, com rampa de aceleração. Assim o loop() não precisa
//  ficar gerando pulso e pode fazer outras coisas ao mesmo tempo.
// =====================================================================
static FastAccelStepperEngine gerenciador_motores;
static FastAccelStepper* motor_esteira = nullptr;  // nullptr = motor ainda não foi criado
static uint32_t velocidade_atual_micropassos_s = ESTEIRA_VELOCIDADE_TESTES_MICROPASSOS_S;

static bool esteira_iniciar()
{
    gerenciador_motores.init();
    motor_esteira = gerenciador_motores.stepperConnectToPin(PINO_MOTOR_PASSO_PULSO);
    if (motor_esteira == nullptr)
    {
        return false;  // a biblioteca não conseguiu usar este pino
    }
    // true = DIR em HIGH conta para frente; o último número é a espera que o TB6600 pede
    motor_esteira->setDirectionPin(PINO_MOTOR_PASSO_DIRECAO, true, ESTEIRA_ESPERA_TROCA_DIRECAO_US);
    motor_esteira->setEnablePin(PINO_MOTOR_PASSO_HABILITA);  // ativo em LOW, como o TB6600
    motor_esteira->setAutoEnable(true);  // energiza sozinho quando vai andar e solta quando para
    motor_esteira->setDelayToEnable(ESTEIRA_ESPERA_APOS_HABILITAR_US);
    motor_esteira->setDelayToDisable(ESTEIRA_DESLIGA_MOTOR_PARADO_APOS_MS);
    motor_esteira->setSpeedInHz(velocidade_atual_micropassos_s);
    motor_esteira->setAcceleration(ESTEIRA_ACELERACAO_MICROPASSOS_S2);
    motor_esteira->disableOutputs();  // começa solto
    return true;
}

bool esteira_andar_micropassos(int32_t quantidade_micropassos)
{
    if (motor_esteira == nullptr || quantidade_micropassos == 0)
    {
        return false;
    }
    return motor_esteira->move(quantidade_micropassos) == MOVE_OK;  // move = relativo à posição atual
}

bool esteira_andar_milimetros(float milimetros)
{
    return esteira_andar_micropassos(milimetros_para_micropassos(milimetros));
}

bool esteira_ir_para_posicao(int32_t posicao_micropassos)
{
    if (motor_esteira == nullptr)
    {
        return false;
    }
    return motor_esteira->moveTo(posicao_micropassos) == MOVE_OK;  // moveTo = posição absoluta
}

bool esteira_girar_sem_parar()
{
    if (motor_esteira == nullptr)
    {
        return false;
    }
    return motor_esteira->runForward() == MOVE_OK;
}

bool esteira_esta_andando()
{
    return motor_esteira != nullptr && motor_esteira->isRunning();
}

int32_t esteira_posicao_atual()
{
    return (motor_esteira != nullptr) ? motor_esteira->getCurrentPosition() : 0;
}

void esteira_parar_com_rampa()
{
    if (motor_esteira != nullptr)
    {
        motor_esteira->stopMove();  // desacelera usando a rampa
    }
}

void esteira_parar_imediatamente()
{
    if (motor_esteira != nullptr)
    {
        motor_esteira->forceStop();       // para sem rampa
        motor_esteira->disableOutputs();  // solta o motor
    }
    digitalWrite(PINO_MOTOR_PASSO_HABILITA, HIGH);  // garantia extra: TB6600 desabilitado
}

void esteira_energizar_motor(bool energizar)
{
    if (motor_esteira == nullptr)
    {
        return;
    }
    if (energizar)
    {
        motor_esteira->enableOutputs();  // motor "trava" no lugar
    }
    else
    {
        motor_esteira->disableOutputs();  // motor solto (gira com a mão)
    }
}

void esteira_definir_velocidade(uint32_t micropassos_por_segundo)
{
    velocidade_atual_micropassos_s = micropassos_por_segundo;
    if (motor_esteira != nullptr)
    {
        motor_esteira->setSpeedInHz(micropassos_por_segundo);
    }
}

uint32_t esteira_velocidade_atual()
{
    return velocidade_atual_micropassos_s;
}

// =====================================================================
//  6) SENSOR DE COR AS7341 (I2C)
//  Aqui só existe a leitura "crua". As contas da cor estão em lib/cor_math.
// =====================================================================
static Adafruit_AS7341 sensor_cor;
static bool sensor_cor_respondeu = false;
static uint8_t indice_ganho_atual = SENSOR_COR_INDICE_GANHO_PADRAO;

// A biblioteca entrega 12 valores, porque o chip lê em duas metades:
// [0..3]=F1..F4  [4]=CLEAR  [5]=NIR  [6..9]=F5..F8  [10]=CLEAR  [11]=NIR
// Esta tabela diz onde está cada um dos canais F1..F8 dentro desses 12.
static const uint8_t POSICAO_DOS_CANAIS_F[8] = {0, 1, 2, 3, 6, 7, 8, 9};

static bool sensor_cor_iniciar()
{
    // Sem resposta no I2C: desiste logo (a biblioteca ficaria esperando vários segundos)
    if (!dispositivo_responde_no_i2c(ENDERECO_I2C_SENSOR_COR) || !sensor_cor.begin(ENDERECO_I2C_SENSOR_COR, &Wire))
    {
        sensor_cor_respondeu = false;
        return false;
    }
    bool configurou = sensor_cor.setATIME(SENSOR_COR_ATIME);
    configurou = sensor_cor.setASTEP(SENSOR_COR_ASTEP) && configurou;
    configurou = sensor_cor.setGain((as7341_gain_t)indice_ganho_atual) && configurou;
    sensor_cor_respondeu = configurou;
    return configurou;
}

bool sensor_cor_esta_pronto()
{
    return sensor_cor_respondeu || sensor_cor_iniciar();
}

bool sensor_cor_fazer_leitura(LeituraSensorCor& leitura)
{
    if (!sensor_cor_respondeu || !dispositivo_responde_no_i2c(ENDERECO_I2C_SENSOR_COR))
    {
        return false;
    }
    // Começa a medição e espera terminar, com tempo limite
    // (a função pronta da biblioteca esperaria para sempre se o sensor travasse).
    sensor_cor.startReading();
    const uint32_t inicio_ms = millis();
    while (!sensor_cor.checkReadingProgress())
    {
        if (millis() - inicio_ms >= SENSOR_COR_TEMPO_LIMITE_MS)
        {
            return false;  // demorou demais: desiste
        }
        delay(2);
    }
    uint16_t valores_brutos[12];
    if (!sensor_cor.getAllChannels(valores_brutos))
    {
        return false;
    }
    // Copia F1..F8 para a ordem certa e confere se algum saturou
    leitura.saturou = false;
    for (uint8_t canal = 0; canal < 8; canal++)
    {
        leitura.canais_f1_a_f8[canal] = valores_brutos[POSICAO_DOS_CANAIS_F[canal]];
        if (leitura.canais_f1_a_f8[canal] >= SENSOR_COR_LIMITE_SATURACAO)
        {
            leitura.saturou = true;
        }
    }
    // CLEAR e NIR aparecem nas duas metades: usa a média
    leitura.canal_clear = (uint16_t)(((uint32_t)valores_brutos[4] + valores_brutos[10]) / 2);
    leitura.canal_infravermelho = (uint16_t)(((uint32_t)valores_brutos[5] + valores_brutos[11]) / 2);
    return true;
}

bool sensor_cor_definir_ganho(uint8_t indice_ganho)
{
    if (indice_ganho > 10)
    {
        return false;  // o AS7341 só tem os índices 0 a 10
    }
    indice_ganho_atual = indice_ganho;
    return sensor_cor_respondeu ? sensor_cor.setGain((as7341_gain_t)indice_ganho) : true;
}

uint8_t sensor_cor_indice_ganho()
{
    return indice_ganho_atual;
}

// Cada índice dobra o ganho: índice 0 = 0,5x, 1 = 1x, 2 = 2x ... ganho = 0,5 × 2^índice
float sensor_cor_ganho_multiplicador()
{
    return 0.5f * (float)(1UL << indice_ganho_atual);
}

float sensor_cor_tempo_integracao_ms()
{
    return SENSOR_COR_TEMPO_INTEGRACAO_MS;
}
