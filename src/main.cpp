// =====================================================================
//  Máquina separadora de tampas - TCC Técnico em Eletrônica (CIMOL, 2026)
//  Gabriel Ricardo Haag Gil e Laura Rafaely Barboza dos Santos
//
//  Separa tampas plásticas por cor (sensor AS7341) e retira as de metal
//  (sensor indutivo). Comece a ler o código por aqui, depois veja o
//  include/projeto.h (o "índice" de todas as funções).
// =====================================================================
#include "projeto.h"
#include <Wire.h>

// setup(): roda UMA vez, quando o ESP32 liga
void setup()
{
    // 1) Antes de tudo: saídas em estado seguro (motor solto, vibração e LED desligados)
    hardware_colocar_em_estado_seguro();

    // 2) Serial Monitor, para mensagens e comandos de teste
    Serial.begin(VELOCIDADE_SERIAL);
    delay(300);  // dá tempo do Serial Monitor conectar

    // 3) Barramento I2C (sensor de cor, servos e display)
    Wire.begin(PINO_I2C_SDA, PINO_I2C_SCL);
    Wire.setClock(FREQUENCIA_I2C_HZ);

    // 4) Cada parte do programa se prepara (a ordem importa)
    hardware_iniciar();         // peças
    maquina_iniciar();          // ajustes e calibrações salvas na memória
    rede_iniciar();             // Wi-Fi do ESP32 e página de configuração
    relatorio_nuvem_iniciar();  // tarefa de envio do relatório (núcleo 0)
    interface_iniciar();        // encoder + display + menu
    bancada_iniciar();          // comandos pelo Serial
}

// loop(): roda sem parar, milhares de vezes por segundo.
// Cada função faz um pedaço pequeno e volta logo (nenhuma fica esperando),
// por isso as quatro parecem rodar "ao mesmo tempo".
void loop()
{
    maquina_loop();    // emergência e ciclo da separação
    interface_loop();  // encoder e display
    rede_loop();       // página de configuração
    bancada_loop();    // comandos digitados no Serial
}
