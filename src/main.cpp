// =====================================================================
//  Máquina separadora de tampas - TCC Técnico em Eletrônica (CIMOL, 2026)
//  Gabriel Ricardo Haag Gil e Laura Rafaely Barboza dos Santos
//  Separa tampas plásticas por cor (AS7341) e retira as de metal (indutivo).
// =====================================================================
#include "projeto.h"
#include <Wire.h>

void setup()
{
    // 1) PRIMEIRO DE TUDO: todas as saídas em estado seguro
    //    (driver do motor desabilitado, PWM em zero, LED apagado)
    hardware_estado_seguro();

    Serial.begin(SERIAL_BAUD);
    delay(300);

    // 2) Barramento I2C (sensor de cor, servos e OLED)
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    Wire.setClock(I2C_CLOCK_HZ);

    // 3) Hardware, depois o que foi salvo na memória, depois as interfaces
    hardware_iniciar();
    maquina_iniciar();    // ajustes e calibrações salvas
    rede_iniciar();       // Wi-Fi do ESP32 e página do e-mail
    email_iniciar();      // tarefa de envio do relatório no núcleo 0
    interface_iniciar();  // encoder + OLED + menu
    bancada_iniciar();    // comandos pelo Serial
}

void loop()
{
    // Cada função faz um pedaço pequeno e devolve logo (nenhuma trava o loop),
    // então as quatro "rodam juntas".
    maquina_loop();    // emergência e ciclo de separação
    interface_loop();  // encoder e tela
    rede_loop();       // página web
    bancada_loop();    // comandos digitados no Serial
}
