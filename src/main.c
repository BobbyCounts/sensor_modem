#include <zephyr/bluetooth/bluetooth.h>
#include "wenet_ble.h"

int main(void)
{
	int err;

	// Enable BLE
	err = bt_enable(NULL);
	if (err) {
		printk("Bluetooth init failed (err %d)\n", err);
		return -1;
	}
	start_ble();


	while(1){
		k_sleep(K_SECONDS(5));
		// print_all_rssi();
	}

    return 0;
}