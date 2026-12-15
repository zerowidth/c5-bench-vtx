// Console for the bench VTX: tx broadcasts the test scene; scene, tlcal and tlset are for working on its timing.
#include "sdkconfig.h"
#include "nvs_flash.h"
#include "esp_console.h"
#include "esp_mac.h"
#include "esp_log.h"
#include "esp_phy_cert_test.h"

void register_scene_cmd(void);

void app_main(void)
{
    ESP_ERROR_CHECK(nvs_flash_init());

    // No REPL: the broadcast task reads the console itself (see cmd_scene.c), and printf goes to the USB FIFO
    // without a driver, so output works with interrupts off.
    esp_console_config_t console_config = ESP_CONSOLE_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_init(&console_config));

    // librftest needs the Wi-Fi power domain up before tx can start the tone
    esp_wifi_power_domain_on();
    esp_phy_rftest_config(1);
    esp_phy_rftest_init();

    esp_log_level_set("phy", ESP_LOG_WARN);  // it logs every tone start and stop
    esp_log_level_set("main_task", ESP_LOG_WARN);
    esp_console_register_help_command();

    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_BASE);
    // the same MAC is the USB serial number tools/port.py lists, to tell boards apart
    printf("\nc5-bench-vtx (MAC %02X:%02X:%02X:%02X:%02X:%02X): 'tx on R1' broadcasts the test scene, 'help' lists commands.\n\n",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    register_scene_cmd();
}
