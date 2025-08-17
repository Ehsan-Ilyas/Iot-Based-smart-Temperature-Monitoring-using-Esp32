#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "mqtt_client.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"   // for esp_rom_delay_us()

#define WIFI_SSID       "Kasnet 0323777213"
#define WIFI_PASS       "ilyas9090"
#define MQTT_URI        "mqtt://broker.hivemq.com"
#define DHT_PIN         GPIO_NUM_4   // DHT11 data pin

static const char *TAG = "DHT_MQTT";
static esp_mqtt_client_handle_t client;

/* ---------------- WiFi ---------------- */
static void wifi_event_handler(void* arg, esp_event_base_t event_base,
                               int32_t event_id, void* event_data) {
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        esp_wifi_connect();
        ESP_LOGI(TAG, "Retrying WiFi...");
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* event = (ip_event_got_ip_t*) event_data;
        ESP_LOGI(TAG, "Got IP:" IPSTR, IP2STR(&event->ip_info.ip));
    }
}

static void wifi_init(void) {
    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);

    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                        &wifi_event_handler, NULL, &instance_any_id);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                        &wifi_event_handler, NULL, &instance_got_ip);

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASS,
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
        },
    };
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
    esp_wifi_start();
}

/* ---------------- MQTT ---------------- */
static void mqtt_app_start(void) {
    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = MQTT_URI,
    };
    client = esp_mqtt_client_init(&mqtt_cfg);
    esp_mqtt_client_start(client);
}

/* ---------------- DHT11 Driver ---------------- */
static int dht11_read(int *temperature, int *humidity) {
    int bits[40];
    int i = 0, j = 0;

    gpio_set_direction(DHT_PIN, GPIO_MODE_OUTPUT);
    gpio_set_level(DHT_PIN, 0);
    esp_rom_delay_us(20000);   // 20ms LOW
    gpio_set_level(DHT_PIN, 1);
    esp_rom_delay_us(40);

    gpio_set_direction(DHT_PIN, GPIO_MODE_INPUT);

    // Wait for DHT response
    while (gpio_get_level(DHT_PIN) == 1 && i < 100) { esp_rom_delay_us(1); i++; }
    while (gpio_get_level(DHT_PIN) == 0 && i < 100) { esp_rom_delay_us(1); i++; }
    while (gpio_get_level(DHT_PIN) == 1 && i < 100) { esp_rom_delay_us(1); i++; }

    // Read 40 bits
    for (j = 0; j < 40; j++) {
        while (gpio_get_level(DHT_PIN) == 0) {}
        esp_rom_delay_us(30);
        if (gpio_get_level(DHT_PIN) == 1) {
            bits[j] = 1;
            while (gpio_get_level(DHT_PIN) == 1) {}
        } else {
            bits[j] = 0;
        }
    }

    // Convert bits into bytes
    int data[5] = {0,0,0,0,0};
    for (i = 0; i < 40; i++) {
        data[i/8] <<= 1;
        data[i/8] |= bits[i];
    }

    // Checksum validation (fixed parentheses)
    if (((data[0] + data[1] + data[2] + data[3]) & 0xFF) != data[4]) {
        return -1; // checksum fail
    }

    *humidity = data[0];
    *temperature = data[2];
    return 0;
}

/* ---------------- DHT + Publish Task ---------------- */
void dht_task(void *pvParameters) {
    int temperature, humidity;
    char temp_str[16], hum_str[16];

    while (1) {
        if (dht11_read(&temperature, &humidity) == 0) {
            ESP_LOGI(TAG, "Temp: %d°C  Hum: %d%%", temperature, humidity);
            sprintf(temp_str, "%d", temperature);
            sprintf(hum_str, "%d", humidity);
            esp_mqtt_client_publish(client, "esp32/dht/temp", temp_str, 0, 1, 0);
            esp_mqtt_client_publish(client, "esp32/dht/hum", hum_str, 0, 1, 0);
        } else {
            ESP_LOGE(TAG, "DHT read error");
        }
        vTaskDelay(5000 / portTICK_PERIOD_MS);
    }
}

/* ---------------- MAIN ---------------- */
void app_main(void) {
    ESP_ERROR_CHECK(nvs_flash_init());
    wifi_init();
    mqtt_app_start();
    xTaskCreate(dht_task, "dht_task", 4096, NULL, 5, NULL);
}
