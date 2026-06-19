#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_wifi.h"
#include "esp_now.h"
#include "esp_rom_sys.h"
#include "nvs_flash.h" 

// Pinos
#define BTN_1 33
#define BTN_2 32
#define BTN_3 25
#define BTN_4 26
#define LED_LIGADO 4
#define LED_LINK   2
#define BUZZER     22

typedef struct __attribute__((packed)) {
    uint8_t botoes[4];
} pacote_t;

// =============================================================================
// CONFIGURAÇÃO DE HARDWARE (VISUAL)
// =============================================================================
void inicializar_hardware() {
    // Configura LEDs e Buzzer como Saída
    gpio_set_direction(LED_LIGADO, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_LINK, GPIO_MODE_OUTPUT);
    gpio_set_direction(BUZZER, GPIO_MODE_OUTPUT);

    // Configura os 4 botões com Pull-Up interno ativo
    uint64_t mask = (1ULL<<BTN_1) | (1ULL<<BTN_2) | (1ULL<<BTN_3) | (1ULL<<BTN_4);
    gpio_config_t io = { 
        .pin_bit_mask = mask, 
        .mode = GPIO_MODE_INPUT, 
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    gpio_config(&io);

    // Bip de inicialização bem-sucedida
    gpio_set_level(LED_LIGADO, 1);
    gpio_set_level(BUZZER, 1);
    vTaskDelay(pdMS_TO_TICKS(200));
    gpio_set_level(BUZZER, 0);
}

// =============================================================================
// TASK: VARREDURA DOS BOTÕES E ENVIO (DEBOUNCE / EVENTOS)
// =============================================================================
void vTask_ControleRemoto(void *pvParameters) {
    pacote_t dados = {0};
    uint8_t peer_addr[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}; // Endereço de Broadcast

    while (1) {
        bool mudou = false;
        bool apertou = false;   
        
        // Lê o estado físico invertendo o valor (0 = Apertado -> vira 1)
        uint8_t estados_atuais[4] = {
            !gpio_get_level(BTN_1), 
            !gpio_get_level(BTN_2), 
            !gpio_get_level(BTN_3), 
            !gpio_get_level(BTN_4)
        };

        // Máquina de Processamento de Estados dos Botões (Debounce e Transição)
        for(int i = 0; i < 4; i++) {
            if(dados.botoes[i] != estados_atuais[i]) {
                if(estados_atuais[i] == 1) {
                    apertou = true;
                }
                dados.botoes[i] = estados_atuais[i];
                mudou = true;
            }
        }

        if (apertou) { 
            gpio_set_level(LED_LINK, 1);
            vTaskDelay(pdMS_TO_TICKS(50)); // Pisca rápido indicando transmissão ativa
            gpio_set_level(LED_LINK, 0);
        }

        // Transmite via ESP-NOW apenas se houver mudança de estado (Economia de banda)
        if (mudou) {
            esp_now_send(peer_addr, (uint8_t*)&dados, sizeof(dados));
        }
        
        vTaskDelay(pdMS_TO_TICKS(40)); // Janela ideal de Varredura/Debounce
    }
}

// =============================================================================
// MAIN (APENAS INICIALIZAÇÃO)
// =============================================================================
void app_main(void) {
    // 1. Inicializa Memória NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // 2. Inicializa Periféricos
    inicializar_hardware();
    
    // 3. Inicializa pilha Wi-Fi em modo Station (Requisito do ESP-NOW)
    esp_netif_init();
    esp_event_loop_create_default();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();

    // Alinha o controle rigidamente no Canal 1 para casar com o Console isolado
    esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);

    // 4. Inicializa o protocolo ESP-NOW
    ESP_ERROR_CHECK(esp_now_init());

    // 5. Configura e Registra o par (Peer) de transmissão em Broadcast de forma segura
    esp_now_peer_info_t peer = {0}; // Zera a estrutura para evitar lixo de memória
    memset(&peer, 0, sizeof(esp_now_peer_info_t));
    memset(peer.peer_addr, 0xFF, 6); // Endereço FF:FF:FF:FF:FF:FF
    peer.channel = 1;
    peer.encrypt = false;
    peer.ifidx = WIFI_IF_STA; // Define explicitamente a interface (Obrigatório no IDF v5+)

    ESP_ERROR_CHECK(esp_now_add_peer(&peer));

    // 6. Cria a Task dedicada do Controle Remoto
    xTaskCreate(vTask_ControleRemoto, "Task_Controle", 3072, NULL, 5, NULL);
}