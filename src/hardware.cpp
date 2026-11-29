// =====================================================================
//  hardware.cpp - PWM, entradas, servos, esteira e sensor de cor
//  (só liga, desliga, lê e escreve; quem decide é o maquina.cpp)
// =====================================================================
#include "projeto.h"
#include <Wire.h>
#include <Adafruit_PWMServoDriver.h>
#include <Adafruit_AS7341.h>
#include <FastAccelStepper.h>

// A API do PWM (LEDC) mudou do Arduino-ESP32 2.x para o 3.x. O projeto usa o 2.0.17
// (platformio.ini); o #if isola a diferença caso alguém atualize a plataforma.
//   2.x: ledcSetup(canal, freq, bits) + ledcAttachPin(pino, canal) + ledcWrite(canal, duty)
//   3.x: ledcAttach(pino, freq, bits)                              + ledcWrite(pino,  duty)
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
#define LEDC_API_3X 1
#else
#define LEDC_API_3X 0
#endif

// =====================================================================
//  2) PWM DOS MOTORES - dados de cada saída
// =====================================================================
struct SaidaPwm
{
    uint8_t pino;
    uint8_t canal_ledc;  // usado só na API 2.x
    uint32_t freq_hz;
    uint8_t percentual;
};

static SaidaPwm saidas[3] = {
    {PIN_PWM_VIB1, LEDC_CANAL_VIB1, PWM_FREQ_PADRAO_HZ, 0},          // índice 0 = vibração 1
    {PIN_PWM_VIB2, LEDC_CANAL_VIB2, PWM_FREQ_PADRAO_HZ, 0},          // índice 1 = vibração 2
    {PIN_PWM_MOTOR_CC, LEDC_CANAL_MOTOR_CC, PWM_FREQ_PADRAO_HZ, 0},  // índice 2 = motor CC
};
static const uint8_t IDX_MOTOR_CC = 2;
static bool led_ligado = false;

// =====================================================================
//  1) ESTADO SEGURO E INÍCIO
// =====================================================================
void hardware_estado_seguro()
{
    // Ordem importa: primeiro o que pode causar dano se ficar ligado.
    pinMode(PIN_EN, OUTPUT);
    digitalWrite(PIN_EN, HIGH);  // driver do motor de passo desabilitado
    pinMode(PIN_STEP, OUTPUT);
    digitalWrite(PIN_STEP, LOW);
    pinMode(PIN_DIR, OUTPUT);
    digitalWrite(PIN_DIR, LOW);
    for (uint8_t i = 0; i < 3; i++)
    {
        pinMode(saidas[i].pino, OUTPUT);
        digitalWrite(saidas[i].pino, LOW);  // vibração e motor CC desligados
    }
    pinMode(PIN_LED_AS7341, OUTPUT);
    digitalWrite(PIN_LED_AS7341, !NIVEL_LED_LIGADO);  // LED apagado
    led_ligado = false;
}

// Converte 0..100 % em duty de 0..1023 (10 bits)
static uint32_t duty_de(uint8_t percentual)
{
    const uint32_t maximo = (1UL << PWM_RESOLUCAO_BITS) - 1;
    return (percentual >= 100) ? maximo : (maximo * percentual) / 100;
}

static void escrever_duty(SaidaPwm& s)
{
#if LEDC_API_3X
    ledcWrite(s.pino, duty_de(s.percentual));
#else
    ledcWrite(s.canal_ledc, duty_de(s.percentual));
#endif
}

static void configurar_saida(SaidaPwm& s)
{
#if LEDC_API_3X
    ledcAttach(s.pino, s.freq_hz, PWM_RESOLUCAO_BITS);
#else
    ledcSetup(s.canal_ledc, s.freq_hz, PWM_RESOLUCAO_BITS);
    ledcAttachPin(s.pino, s.canal_ledc);
#endif
    escrever_duty(s);
}

void hardware_iniciar()
{
    // Entradas. GPIO34, 35, 36 e 39 não têm pull-up interno: o pull-up é externo.
    pinMode(PIN_INDUTIVO, INPUT);
    pinMode(PIN_IR1, INPUT);
    pinMode(PIN_IR2, INPUT);
    pinMode(PIN_EMERGENCIA, INPUT);
    pinMode(PIN_IR3, INPUT_PULLUP);
    pinMode(PIN_IR4, INPUT_PULLUP);
    pinMode(PIN_ENC_CLK, INPUT_PULLUP);
    pinMode(PIN_ENC_DT, INPUT_PULLUP);
    pinMode(PIN_ENC_SW, INPUT_PULLUP);

    // PWM: as três saídas começam em 0 %
    for (uint8_t i = 0; i < 3; i++)
    {
        configurar_saida(saidas[i]);
    }

    // Esteira, servos e sensor de cor (cada um avisa no Serial se não responder)
    if (!esteira_iniciar())
    {
        Serial.println("ERRO: o gerador de pulsos da esteira nao iniciou!");
    }
    esteira_parar_emergencia();  // garante EN = HIGH depois que a biblioteca assumiu o pino
    if (!servos_iniciar())
    {
        Serial.println("AVISO: PCA9685 (servos) nao respondeu em 0x40.");
    }
    if (!sensor_cor_iniciar())
    {
        Serial.println("AVISO: AS7341 (cor) nao respondeu em 0x39.");
    }
}

// =====================================================================
//  2) PWM DOS MOTORES E LED
// =====================================================================
static uint32_t limitar_freq(uint32_t hz)
{
    if (hz < PWM_FREQ_MIN_HZ)
    {
        return PWM_FREQ_MIN_HZ;
    }
    if (hz > PWM_FREQ_MAX_HZ)
    {
        return PWM_FREQ_MAX_HZ;
    }
    return hz;
}

static void mudar_frequencia(SaidaPwm& s, uint32_t hz)
{
    s.freq_hz = limitar_freq(hz);
#if LEDC_API_3X
    ledcChangeFrequency(s.pino, s.freq_hz, PWM_RESOLUCAO_BITS);
#else
    ledcSetup(s.canal_ledc, s.freq_hz, PWM_RESOLUCAO_BITS);  // reconfigura o canal
#endif
    escrever_duty(s);
}

bool vibracao_definir(uint8_t canal, uint8_t percentual)
{
    if (canal < 1 || canal > 2)
    {
        return false;
    }
    SaidaPwm& s = saidas[canal - 1];
    s.percentual = (percentual > 100) ? 100 : percentual;
    escrever_duty(s);
    return true;
}

bool vibracao_definir_freq(uint8_t canal, uint32_t hz)
{
    if (canal < 1 || canal > 2)
    {
        return false;
    }
    mudar_frequencia(saidas[canal - 1], hz);
    return true;
}

uint8_t vibracao_percentual(uint8_t canal)
{
    return (canal >= 1 && canal <= 2) ? saidas[canal - 1].percentual : 0;
}

uint32_t vibracao_freq(uint8_t canal)
{
    return (canal >= 1 && canal <= 2) ? saidas[canal - 1].freq_hz : 0;
}

void motor_cc_definir(uint8_t percentual)
{
    saidas[IDX_MOTOR_CC].percentual = (percentual > 100) ? 100 : percentual;
    escrever_duty(saidas[IDX_MOTOR_CC]);
}

void motor_cc_definir_freq(uint32_t hz)
{
    mudar_frequencia(saidas[IDX_MOTOR_CC], hz);
}

uint8_t motor_cc_percentual()
{
    return saidas[IDX_MOTOR_CC].percentual;
}

uint32_t motor_cc_freq()
{
    return saidas[IDX_MOTOR_CC].freq_hz;
}

void pwm_parar_todos()
{
    for (uint8_t i = 0; i < 3; i++)
    {
        saidas[i].percentual = 0;
        escrever_duty(saidas[i]);
    }
}

void led_iluminacao(bool ligado)
{
    led_ligado = ligado;
    digitalWrite(PIN_LED_AS7341, ligado ? NIVEL_LED_LIGADO : !NIVEL_LED_LIGADO);
}

bool led_iluminacao_ligado()
{
    return led_ligado;
}

// =====================================================================
//  3) ENTRADAS
// =====================================================================
static const uint8_t PINOS_IR[IR_QTD] = {PIN_IR1, PIN_IR2, PIN_IR3, PIN_IR4};

bool indutivo_bruto()
{
    return digitalRead(PIN_INDUTIVO) == NIVEL_METAL;
}

// Debounce do indutivo: só confirma metal se TODAS as leituras seguidas indicarem metal.
// Filtra ruído elétrico do motor de passo e dos servos.
bool metal_confirmado()
{
    for (uint8_t i = 0; i < INDUTIVO_LEITURAS; i++)
    {
        if (!indutivo_bruto())
        {
            return false;
        }
        if (i + 1 < INDUTIVO_LEITURAS)
        {
            delay(INDUTIVO_INTERVALO_MS);
        }
    }
    return true;
}

bool ir_presente(uint8_t n)
{
    if (n < 1 || n > IR_QTD)
    {
        return false;
    }
    return digitalRead(PINOS_IR[n - 1]) == NIVEL_TAMPA_IR;
}

bool emergencia_ativa()
{
    return digitalRead(PIN_EMERGENCIA) == NIVEL_EMERGENCIA;
}

// Emergência com TRAVA: dispara na mesma hora em que o pino vai para HIGH,
// mas só libera depois de EMERGENCIA_LIBERA_MS seguidos em LOW (evita "pisca").
bool emergencia_estavel()
{
    static bool travada = false;
    static uint32_t ultimo_ativo_ms = 0;
    if (emergencia_ativa())
    {
        travada = true;
        ultimo_ativo_ms = millis();
    }
    else if (travada && (millis() - ultimo_ativo_ms) >= EMERGENCIA_LIBERA_MS)
    {
        travada = false;
    }
    return travada;
}

bool encoder_clk()
{
    return digitalRead(PIN_ENC_CLK);
}

bool encoder_dt()
{
    return digitalRead(PIN_ENC_DT);
}

bool encoder_sw_apertado()
{
    return digitalRead(PIN_ENC_SW) == LOW;
}

// =====================================================================
//  4) SERVOS (PCA9685, I2C 0x40)
//  Os servos NÃO recebem pulso ao ligar: ficam soltos até o primeiro comando.
// =====================================================================
static Adafruit_PWMServoDriver pca(I2C_ADDR_PCA9685);
static bool pca_presente = false;
static int servo_us[SERVOS_QTD];  // último pulso enviado a cada canal (-1 = solto)

static bool responde_no_i2c(uint8_t endereco)
{
    Wire.beginTransmission(endereco);
    return Wire.endTransmission() == 0;
}

bool servos_iniciar()
{
    for (uint8_t i = 0; i < SERVOS_QTD; i++)
    {
        servo_us[i] = -1;
    }
    pca_presente = responde_no_i2c(I2C_ADDR_PCA9685);
    if (!pca_presente)
    {
        return false;
    }
    pca.begin();  // reinicia o chip: todas as saídas desligadas
    pca.setOscillatorFrequency(PCA9685_OSC_HZ);
    pca.setPWMFreq(SERVO_FREQ_HZ);
    return true;
}

bool servos_presente()
{
    return pca_presente;
}

// O PCA9685 pode ter sido ligado depois do boot: tenta de novo na hora de usar
bool servos_prontos()
{
    return pca_presente || servos_iniciar();
}

bool servo_escrever_us(uint8_t canal, uint16_t us)
{
    if (!pca_presente || canal >= SERVOS_QTD)
    {
        return false;
    }
    if (us < SERVO_US_MIN)
    {
        us = SERVO_US_MIN;
    }
    if (us > SERVO_US_MAX)
    {
        us = SERVO_US_MAX;
    }
    pca.writeMicroseconds(canal, us);
    servo_us[canal] = us;
    return true;
}

bool servo_desligar(uint8_t canal)
{
    if (!pca_presente || canal >= SERVOS_QTD)
    {
        return false;
    }
    pca.setPWM(canal, 0, 4096);  // "full off": sem pulso, o servo fica solto
    servo_us[canal] = -1;
    return true;
}

void servos_desligar_todos()
{
    for (uint8_t i = 0; i < SERVOS_QTD; i++)
    {
        servo_desligar(i);
    }
}

int servo_us_atual(uint8_t canal)
{
    return (canal < SERVOS_QTD) ? servo_us[canal] : -1;
}

// Diagnóstico: lê de volta o que o chip realmente guardou
static bool ler_registrador(uint8_t reg, uint8_t* valor)
{
    Wire.beginTransmission(I2C_ADDR_PCA9685);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0)
    {
        return false;
    }
    if (Wire.requestFrom((uint8_t)I2C_ADDR_PCA9685, (uint8_t)1) != 1)
    {
        return false;
    }
    *valor = Wire.read();
    return true;
}

void servos_diagnostico(uint8_t canal)
{
    uint8_t mode1, mode2, prescale, on_l, on_h, off_l, off_h;
    const uint8_t base = 0x06 + 4 * canal;  // registrador LEDn_ON_L do canal
    if (!ler_registrador(0x00, &mode1) || !ler_registrador(0x01, &mode2) ||
        !ler_registrador(0xFE, &prescale) || !ler_registrador(base, &on_l) ||
        !ler_registrador(base + 1, &on_h) || !ler_registrador(base + 2, &off_l) ||
        !ler_registrador(base + 3, &off_h))
    {
        Serial.println("  ERRO: o PCA9685 nao respondeu na leitura dos registradores.");
        return;
    }
    // O PCA9685 conta 4096 "ticks" por período; o pulso vai do tick ON até o tick OFF
    const uint16_t ligar = ((uint16_t)(on_h & 0x1F) << 8) | on_l;
    const uint16_t desligar = ((uint16_t)(off_h & 0x1F) << 8) | off_l;
    const bool full_off = (off_h & 0x10) != 0;
    const bool full_on = (on_h & 0x10) != 0;
    const float us_por_tick = 1000000.0f * (prescale + 1) / (float)PCA9685_OSC_HZ;
    Serial.printf("  MODE1 = 0x%02X (esperado 0x21: bit SLEEP = 0)%s\n", mode1,
                  (mode1 & 0x10) ? "  <- CHIP DORMINDO!" : "");
    Serial.printf("  MODE2 = 0x%02X\n", mode2);
    Serial.printf("  PRESCALE = %u (esperado 131 para 50 Hz)\n", prescale);
    Serial.printf("  Canal %u: ON=%u OFF=%u%s%s -> pulso de %.0f us (%.1f us por tick)\n", canal, ligar,
                  desligar, full_on ? " [FULL ON]" : "", full_off ? " [FULL OFF = sem pulso]" : "",
                  full_off ? 0.0f : (desligar - ligar) * us_por_tick, us_por_tick);
}

// =====================================================================
//  5) ESTEIRA (NEMA 17 + TMC2209)
//  Pulsos de STEP gerados por hardware (FastAccelStepper), com rampa.
// =====================================================================
static FastAccelStepperEngine motor_engine;
static FastAccelStepper* motor = nullptr;
static uint32_t velocidade_hz = STEPPER_VEL_HZ;
static uint32_t aceleracao = STEPPER_ACEL;

bool esteira_iniciar()
{
    motor_engine.init();
    motor = motor_engine.stepperConnectToPin(PIN_STEP);
    if (motor == nullptr)
    {
        return false;
    }
    motor->setDirectionPin(PIN_DIR);
    motor->setEnablePin(PIN_EN);  // ativo em LOW, como o TMC2209
    motor->setAutoEnable(true);   // energiza só quando for mover
    motor->setDelayToEnable(STEPPER_ATRASO_ENABLE_US);
    motor->setDelayToDisable(STEPPER_ATRASO_DESABILITAR_MS);
    motor->setSpeedInHz(velocidade_hz);
    motor->setAcceleration(aceleracao);
    motor->disableOutputs();  // começa desabilitado (EN = HIGH)
    return true;
}

bool esteira_mover_micropassos(int32_t n)
{
    if (motor == nullptr || n == 0)
    {
        return false;
    }
    return motor->move(n) == MOVE_OK;
}

bool esteira_mover_mm(float mm)
{
    return esteira_mover_micropassos(mm_para_micropassos(mm));
}

bool esteira_mover_ate(int32_t posicao)
{
    if (motor == nullptr)
    {
        return false;
    }
    return motor->moveTo(posicao) == MOVE_OK;
}

// Anda para frente sem parar, na velocidade atual (até esteira_parar_* ou um mover_ate)
bool esteira_girar()
{
    if (motor == nullptr)
    {
        return false;
    }
    return motor->runForward() == MOVE_OK;
}

bool esteira_em_movimento()
{
    return motor != nullptr && motor->isRunning();
}

int32_t esteira_posicao()
{
    return motor ? motor->getCurrentPosition() : 0;
}

void esteira_parar_suave()
{
    if (motor)
    {
        motor->stopMove();
    }
}

void esteira_parar_emergencia()
{
    if (motor)
    {
        motor->forceStop();  // sem rampa
        motor->disableOutputs();
    }
    digitalWrite(PIN_EN, HIGH);  // garante o driver desabilitado
}

void esteira_habilitar(bool ligado)
{
    if (motor == nullptr)
    {
        return;
    }
    if (ligado)
    {
        motor->enableOutputs();
    }
    else
    {
        motor->disableOutputs();
    }
}

void esteira_definir_velocidade(uint32_t v)
{
    velocidade_hz = v;
    if (motor)
    {
        motor->setSpeedInHz(v);
    }
}

void esteira_definir_aceleracao(uint32_t a)
{
    aceleracao = a;
    if (motor)
    {
        motor->setAcceleration((int32_t)a);
    }
}

uint32_t esteira_velocidade()
{
    return velocidade_hz;
}

uint32_t esteira_aceleracao()
{
    return aceleracao;
}

// DIAGNÓSTICO: n pulsos de STEP "na mão" (digitalWrite), sem a biblioteca, para
// separar problema de fiação de problema de software. Depois dele, REINICIE a placa.
void esteira_teste_manual(uint32_t n, bool sentido, uint32_t meio_periodo_us)
{
    if (motor)
    {
        motor->forceStop();
    }
    // Devolve o pino STEP ao controle comum (a biblioteca o ligava a um gerador de pulsos)
    gpio_matrix_out(PIN_STEP, SIG_GPIO_OUT_IDX, false, false);
    pinMode(PIN_STEP, OUTPUT);
    digitalWrite(PIN_STEP, LOW);
    digitalWrite(PIN_DIR, sentido ? HIGH : LOW);
    digitalWrite(PIN_EN, LOW);  // habilita o driver
    delay(5);
    for (uint32_t i = 0; i < n; i++)
    {
        digitalWrite(PIN_STEP, HIGH);
        delayMicroseconds(meio_periodo_us);
        digitalWrite(PIN_STEP, LOW);
        delayMicroseconds(meio_periodo_us);
    }
    digitalWrite(PIN_EN, HIGH);  // desabilita de novo
}

// =====================================================================
//  6) SENSOR DE COR AS7341 (I2C 0x39)
//  Aqui só há leitura crua. A matemática da cor está em lib/cor_math.
// =====================================================================
static Adafruit_AS7341 as7341;
static bool as_presente = false;
static uint8_t ganho_idx = SENSOR_GANHO_INDICE;

// O buffer da biblioteca tem 12 valores (o chip lê em duas metades):
// [0..3]=F1..F4  [4]=CLEAR  [5]=NIR  [6..9]=F5..F8  [10]=CLEAR  [11]=NIR
static const uint8_t POS_F[8] = {0, 1, 2, 3, 6, 7, 8, 9};

bool sensor_cor_iniciar()
{
    // Sem resposta no I2C: sai logo (a biblioteca esperaria vários segundos)
    if (!responde_no_i2c(I2C_ADDR_AS7341) || !as7341.begin(I2C_ADDR_AS7341, &Wire))
    {
        as_presente = false;
        return false;
    }
    bool ok = as7341.setATIME(SENSOR_ATIME);
    ok = as7341.setASTEP(SENSOR_ASTEP) && ok;
    ok = as7341.setGain((as7341_gain_t)ganho_idx) && ok;
    as_presente = ok;
    return ok;
}

bool sensor_cor_presente()
{
    return as_presente;
}

bool sensor_cor_pronto()
{
    return as_presente || sensor_cor_iniciar();
}

bool sensor_cor_ler(LeituraCrua& L)
{
    if (!as_presente || !responde_no_i2c(I2C_ADDR_AS7341))
    {
        return false;
    }
    // Leitura com tempo limite: o readAllChannels() da biblioteca esperaria
    // para sempre se o sensor travasse.
    as7341.startReading();
    const uint32_t inicio = millis();
    while (!as7341.checkReadingProgress())
    {
        if (millis() - inicio >= SENSOR_TIMEOUT_MS)
        {
            return false;
        }
        delay(2);
    }
    uint16_t bruto[12];
    if (!as7341.getAllChannels(bruto))
    {
        return false;
    }
    L.saturada = false;
    for (uint8_t k = 0; k < 8; k++)
    {
        L.f[k] = bruto[POS_F[k]];
        if (L.f[k] >= SENSOR_SATURACAO)
        {
            L.saturada = true;
        }
    }
    L.clear = (uint16_t)(((uint32_t)bruto[4] + bruto[10]) / 2);  // média das duas metades
    L.nir = (uint16_t)(((uint32_t)bruto[5] + bruto[11]) / 2);
    return true;
}

bool sensor_cor_definir_ganho(uint8_t indice)
{
    if (indice > 10)
    {
        return false;
    }
    ganho_idx = indice;
    return as_presente ? as7341.setGain((as7341_gain_t)indice) : true;
}

uint8_t sensor_cor_ganho_indice()
{
    return ganho_idx;
}

// Índice 0 = 0,5x, 1 = 1x, 2 = 2x ... cada passo dobra: ganho = 0,5 × 2^índice
float sensor_cor_ganho_x()
{
    return 0.5f * (float)(1UL << ganho_idx);
}

float sensor_cor_tint_ms()
{
    return SENSOR_TINT_MS;
}
