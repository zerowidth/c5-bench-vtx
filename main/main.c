// Console for the bench VTX: ESP-IDF's PHY test commands plus the NTSC transmitters (tx, scene, ntx, ...).
#include "sdkconfig.h"
#include "nvs_flash.h"
#include "esp_console.h"
#include "esp_phy_cert_test.h"
#include "cmd_system.h"
#include "cmd_phy.h"

void register_fm_cmd(void);
void register_ntsc_cmd(void);
void register_scene_cmd(void);

void app_main(void)
{
    ESP_ERROR_CHECK(nvs_flash_init());

    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t repl_config = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_config.prompt = "vtx>";
    esp_console_dev_usb_serial_jtag_config_t usbjtag_config = ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_new_repl_usb_serial_jtag(&usbjtag_config, &repl_config, &repl));

    register_system();
    register_phy_cmd();
    register_fm_cmd();
    register_ntsc_cmd();
    register_scene_cmd();

    // librftest needs the Wi-Fi power domain up before its tone commands work
    esp_wifi_power_domain_on();
    esp_phy_rftest_config(1);
    esp_phy_rftest_init();

    printf("\nc5-bench-vtx: 'tx on R1' broadcasts the test scene, 'help' lists commands.\n\n");
    ESP_ERROR_CHECK(esp_console_start_repl(repl));
}
