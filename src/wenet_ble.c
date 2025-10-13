#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/hci_vs.h>
#include <zephyr/sys/byteorder.h>
#include "wenet_service.h"
#include <zephyr/logging/log.h>
#include "param_stack.h"
#include <zephyr/bluetooth/services/nus.h>

LOG_MODULE_REGISTER(ble_log);

#define ADV_NAME_STR_MAX_LEN (sizeof(CONFIG_BT_DEVICE_NAME))

BUILD_ASSERT(IS_ENABLED(CONFIG_BT_HAS_HCI_VS),
	     "This app requires Zephyr-specific HCI vendor extensions");

static const struct bt_uuid *gatt_ccc_uuid = BT_UUID_GATT_CCC;

typedef struct device_service {
	uint16_t handle;
	struct bt_gatt_service_val service_val;
} device_service_t;

struct device_params {
    const bt_addr_le_t *device_addr;
	uint16_t uart_rx_char_handle;
    uint16_t uart_tx_char_handle;
	uint16_t uart_tx_ccc_handle;
 	uint16_t wenet_binary_char_handle;
	device_service_t wenet_service;
	device_service_t nus_service;
};
static struct device_params connections[CONFIG_BT_MAX_CONN];

static int conn_count = 0;

static void device_found(const bt_addr_le_t *addr, int8_t rssi, uint8_t type, struct net_buf_simple *ad);
static void on_scan_start(struct k_work *work)
{
	int err;

	err = bt_le_scan_start(BT_LE_SCAN_ACTIVE_CONTINUOUS, device_found);
	if (err) {
		LOG_ERR("Scanning failed to start (err %d)", err);
		return;
	}

	LOG_INF("Scanning started");
}
K_WORK_DELAYABLE_DEFINE(scan_start, on_scan_start);

static uint8_t nus_tx_notify_cb(struct bt_conn *conn, struct bt_gatt_subscribe_params *params, const void *data, uint16_t length)
{
	if(conn == NULL){
		LOG_INF("Device is being unpaired");
		param_stack_free_sub(params);
		return BT_GATT_ITER_STOP;
	}
	if(data == NULL){
		LOG_INF("Subscription was removed");
		param_stack_free_sub(params);
		return BT_GATT_ITER_STOP;
	}
	// Maybe later change the ascii conversion to happend in a different thread if needed
	// to avoid blocking the bt_recv thread
	char ascii_packet[508];
	bin2hex((uint8_t *)data, length, ascii_packet, sizeof(ascii_packet));
	LOG_INF("BLE RX: %s", ascii_packet);
	return BT_GATT_ITER_CONTINUE;
}

static void subscribe_complete(struct bt_conn *conn, uint8_t err, struct bt_gatt_subscribe_params *params)
{
	if (err) {
		LOG_ERR("Subscribe failed (err %d)", err);
	} else {
		LOG_INF("Subscribed");
	}
}

static int subscribe_notify(struct bt_conn *conn, uint16_t value_handle, uint16_t ccc_handle, bt_gatt_notify_func_t callback)
{
	struct bt_gatt_subscribe_params *subscribe_params;
	param_stack_get_sub(&subscribe_params);
	subscribe_params->subscribe = subscribe_complete;
	subscribe_params->notify = callback;
	subscribe_params->value = BT_GATT_CCC_NOTIFY;
	subscribe_params->value_handle = value_handle;
	subscribe_params->ccc_handle = ccc_handle;
	return bt_gatt_subscribe(conn, subscribe_params);
}


static uint8_t on_discover_uart_ccc(struct bt_conn *conn,
	const struct bt_gatt_attr *attr,
	struct bt_gatt_discover_params *params)
{
    if (attr) {
		if (bt_uuid_cmp(attr->uuid, BT_UUID_GATT_CCC) == 0) {
        	LOG_INF("CCC Descriptor found at handle 0x%04x", attr->handle);
			uint8_t conn_index = bt_conn_index(conn);
			connections[conn_index].uart_tx_ccc_handle = attr->handle;
			subscribe_notify(conn, connections[conn_index].uart_tx_char_handle, connections[conn_index].uart_tx_ccc_handle, nus_tx_notify_cb);
   		}
        return BT_GATT_ITER_CONTINUE;
    }

	param_stack_free_discover(params);
	LOG_INF("UART CCC Discovery Done");
    return BT_GATT_ITER_STOP;
}

int discover_ccc(struct bt_conn *conn, uint16_t start_handle, uint16_t end_handle, bt_gatt_discover_func_t func)
{
	struct bt_gatt_discover_params *discover_params;
	param_stack_get_discover(&discover_params);

    discover_params->uuid = gatt_ccc_uuid;
    discover_params->start_handle = start_handle;
    discover_params->end_handle = end_handle;
    discover_params->type = BT_GATT_DISCOVER_DESCRIPTOR;
    discover_params->func = func;

	LOG_INF("Starting CCC discovery: start_handle=0x%04x, end_handle=0x%04x", start_handle, end_handle);

	int err = bt_gatt_discover(conn, discover_params);
	if (err) {
		param_stack_free_discover(discover_params);
        LOG_ERR("Failed to start service discovery (err %d)", err);
    }

    return err;
}

// static void discover_ccc(struct bt_conn *conn, uint16_t handle){
//     ccc_params.uuid = BT_UUID_GATT_CCC;
//     ccc_params.start_handle = handle;
//     ccc_params.end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE;
//     ccc_params.type = BT_GATT_DISCOVER_DESCRIPTOR;
//     ccc_params.func = on_discover_ccc;
//     bt_gatt_discover(conn, &ccc_params);
// }

static uint8_t on_discover_char(struct bt_conn *conn,
	const struct bt_gatt_attr *attr,
	struct bt_gatt_discover_params *params)
{
	uint8_t conn_index = bt_conn_index(conn);
	if (attr) {
		struct bt_gatt_chrc *char_val = attr->user_data;
		if(bt_uuid_cmp(char_val->uuid, WENET_SENSOR_CHAR_UUID) == 0){
			connections[conn_index].wenet_binary_char_handle = bt_gatt_attr_value_handle(attr);
			LOG_INF("Found Wenet Sensor Binary Characteristic, handle: 0x%04x", connections[conn_index].wenet_binary_char_handle);
            // discover_ccc(conn, attr->handle + 2);
		}
		else if(bt_uuid_cmp(char_val->uuid, BT_UUID_DECLARE_128(BT_UUID_NUS_RX_CHAR_VAL)) == 0){
			connections[conn_index].uart_rx_char_handle = bt_gatt_attr_value_handle(attr);
			LOG_INF("Found UART RX Characteristic, handle: 0x%04x", connections[conn_index].uart_rx_char_handle);
			// discover_ccc(conn, attr->handle + 2);
		}
        else if(bt_uuid_cmp(char_val->uuid, BT_UUID_DECLARE_128(BT_UUID_NUS_TX_CHAR_VAL)) == 0){
			connections[conn_index].uart_tx_char_handle = bt_gatt_attr_value_handle(attr);
			LOG_INF("Found UART TX Characteristic, handle: 0x%04x", connections[conn_index].uart_tx_char_handle);
            discover_ccc(conn, attr->handle + 2, params->end_handle, on_discover_uart_ccc);
		}
		return BT_GATT_ITER_CONTINUE;
	}

	LOG_INF("Characteristic Discovery Done");
	param_stack_free_discover(params);
	return BT_GATT_ITER_STOP;
}

int discover_characteristic(struct bt_conn *conn, device_service_t *service)
{
	struct bt_gatt_discover_params *discover_params;
	param_stack_get_discover(&discover_params);

	discover_params->uuid = NULL;
	discover_params->func = on_discover_char;
	discover_params->start_handle = service->handle + 1;
	discover_params->end_handle = service->service_val.end_handle;
	discover_params->type = BT_GATT_DISCOVER_CHARACTERISTIC;

	int err = bt_gatt_discover(conn, discover_params);
	if (err) {
		param_stack_free_discover(discover_params);
        LOG_ERR("Failed to start service discovery (err %d)", err);
    }

    return err;
}

static uint8_t on_discover_service(struct bt_conn *conn,
	const struct bt_gatt_attr *attr,
	struct bt_gatt_discover_params *params)
{
	uint8_t conn_index = bt_conn_index(conn);
	if (attr) {
		struct bt_gatt_service_val *service = (struct bt_gatt_service_val *)attr->user_data;
		if(bt_uuid_cmp(service->uuid, WENET_SERVICE_UUID) == 0){
			LOG_INF("Found Wenet Service");
			connections[conn_index].wenet_service.handle = attr->handle;
			connections[conn_index].wenet_service.service_val.uuid = service->uuid;
			connections[conn_index].wenet_service.service_val.end_handle = service->end_handle;
			discover_characteristic(conn, &connections[conn_index].wenet_service);
		}
		else if(bt_uuid_cmp(service->uuid, BT_UUID_NUS_SERVICE) == 0){
			LOG_INF("Found Nordic UART Service");
			connections[conn_index].nus_service.handle = attr->handle;
			connections[conn_index].nus_service.service_val.uuid = service->uuid;
			connections[conn_index].nus_service.service_val.end_handle = service->end_handle;
			discover_characteristic(conn, &connections[conn_index].nus_service);
		}
		return BT_GATT_ITER_CONTINUE;
	}

	LOG_INF("Service Discovery Done");
	param_stack_free_discover(params);
	return BT_GATT_ITER_STOP;
}

int discover_services(struct bt_conn *conn)
{
	struct bt_gatt_discover_params *discover_params;
	param_stack_get_discover(&discover_params);

    discover_params->uuid = NULL;
    discover_params->func = on_discover_service;
    discover_params->start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE;
    discover_params->end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE;
    discover_params->type = BT_GATT_DISCOVER_PRIMARY;

	// Set address
	connections[bt_conn_index(conn)].device_addr = bt_conn_get_dst(conn);

    int err = bt_gatt_discover(conn, discover_params);
    if (err) {
		param_stack_free_discover(discover_params);
        LOG_ERR("Failed to start service discovery (err %d)", err);
    }

    return err;
}

static bool adv_data_parse_cb(struct bt_data *data, void *user_data)
{
    int err;

    bt_addr_le_t *addr = user_data;
    //printk("[AD]: %u data_len %u\n", data->type, data->data_len);
	switch (data->type) {
	case BT_DATA_UUID128_ALL:
    case BT_DATA_UUID128_SOME:
        if (data->data_len == 16) {
            // printk("Found 16 byte service uuid\n");
            struct bt_uuid adv_uuid;
            bt_uuid_create(&adv_uuid, data->data, 16);
            if (bt_uuid_cmp(&adv_uuid, WENET_SERVICE_UUID) == 0) {
                // printk("Found Wenet Service UUID\n");

                err = bt_le_scan_stop();
                if(err){
                    printk("Stop LE scan failed (err %d)", err);
                }

                struct bt_conn *unused_conn = NULL;
                err = bt_conn_le_create(addr, BT_CONN_LE_CREATE_CONN, BT_LE_CONN_PARAM_DEFAULT, &unused_conn);
                if(err){
		            LOG_ERR("Create conn failed (%d)", err);
		            k_work_schedule(&scan_start, K_MSEC(2000));
                }
        	    if (unused_conn) {
		            bt_conn_unref(unused_conn);
                }
	        }
        }
		return false;
	default:
		return true;
	}
}

static void read_conn_rssi(struct bt_conn *conn, void *data)
{
	struct net_buf *buf, *rsp = NULL;
	struct bt_hci_cp_read_rssi *cp;
	struct bt_hci_rp_read_rssi *rp;
	int8_t rssi;

	int err;
	uint16_t handle;

	err = bt_hci_get_conn_handle(conn, &handle);
	if (err) {
		LOG_ERR("Get conn handle err: %d", err);
		return;
	}

	buf = bt_hci_cmd_alloc(K_FOREVER);
	if (!buf) {
		LOG_ERR("Unable to allocate command buffer");
		return;
	}

	cp = net_buf_add(buf, sizeof(*cp));
	cp->handle = sys_cpu_to_le16(handle);

	err = bt_hci_cmd_send_sync(BT_HCI_OP_READ_RSSI, buf, &rsp);
	if (err) {
		LOG_ERR("Read RSSI err: %d", err);
		return;
	}

	rp = (void *)rsp->data;
	rssi = rp->rssi;


	char addr_str[BT_ADDR_LE_STR_LEN];
    bt_addr_le_to_str(bt_conn_get_dst(conn), addr_str, sizeof(addr_str));

	LOG_INF("Conn handle: 0x%04x, Addr: %s, RSSI %d", handle, addr_str, rssi);
	net_buf_unref(rsp);
}

void print_all_rssi(void)
{
	bt_conn_foreach(BT_CONN_TYPE_LE, (void *)read_conn_rssi, NULL);
}

static void device_found(const bt_addr_le_t *addr, int8_t rssi, uint8_t type,
			 struct net_buf_simple *ad)
{

	/* We're only interested in connectable events */
	if (type != BT_GAP_ADV_TYPE_ADV_IND &&
	    type != BT_GAP_ADV_TYPE_ADV_DIRECT_IND) {
		return;
	}

    char addr_str[BT_ADDR_LE_STR_LEN];
    bt_addr_le_to_str(addr, addr_str, sizeof(addr_str));
    // printk("Device found: %s (RSSI %d)\n", addr_str, rssi);

    bt_data_parse(ad, adv_data_parse_cb, (void *)addr);
}

static void mtu_exchange_cb(struct bt_conn *conn, uint8_t err,
			    struct bt_gatt_exchange_params *params)
{
	LOG_INF("%s: MTU exchange %s (%u)", __func__,
	       err == 0U ? "successful" : "failed",
	       bt_gatt_get_mtu(conn));
}

static struct bt_gatt_exchange_params mtu_exchange_params = {
	.func = mtu_exchange_cb
};

static int mtu_exchange(struct bt_conn *conn)
{
	int err;

	LOG_INF("%s: Current MTU = %u", __func__, bt_gatt_get_mtu(conn));

	LOG_INF("%s: Exchange MTU...", __func__);
	err = bt_gatt_exchange_mtu(conn, &mtu_exchange_params);
	if (err) {
		LOG_ERR("%s: MTU exchange failed (err %d)", __func__, err);
	}

	return err;
}

static void connected(struct bt_conn *conn, uint8_t err)
{
	char addr[BT_ADDR_LE_STR_LEN];

	bt_addr_le_to_str(bt_conn_get_dst(conn), addr, sizeof(addr));

	if (err) {
		LOG_ERR("Failed to connect to %s 0x%02x %s", addr, err, bt_hci_err_to_str(err));

		k_work_schedule(&scan_start, K_MSEC(2000));
		return;
	}

	LOG_INF("Connected: %s", addr);
	mtu_exchange(conn);

	// err = get_chars(conn);
	err = discover_services(conn);
	if (err) {
		LOG_ERR("Service Discovery failed, %d", err);
		bt_conn_disconnect(conn, BT_HCI_ERR_UNACCEPT_CONN_PARAM);
	}
	
	const uint8_t peripheral_conn_count = 1;

	conn_count++;
	if (conn_count < CONFIG_BT_MAX_CONN - peripheral_conn_count) {
		k_work_schedule(&scan_start, K_MSEC(2000));
	}
}

static void disconnected(struct bt_conn *conn, uint8_t reason)
{
	char addr[BT_ADDR_LE_STR_LEN];

	bt_addr_le_to_str(bt_conn_get_dst(conn), addr, sizeof(addr));

	LOG_INF("Disconnected: %s, reason 0x%02x %s", addr, reason, bt_hci_err_to_str(reason));

	conn_count--;

	uint8_t conn_index = bt_conn_index(conn);

	// Reste connection info
	memset(&connections[conn_index], 0, sizeof(connections[0]));

	const uint8_t peripheral_conn_count = 1;

	if (conn_count == CONFIG_BT_MAX_CONN - peripheral_conn_count - 1) {
		k_work_schedule(&scan_start, K_MSEC(2000));
	}
}

static bool on_conn_param_req(struct bt_conn *conn, struct bt_le_conn_param *param)
{
	ARG_UNUSED(conn);
	ARG_UNUSED(param);

	return false;
}

static struct bt_conn_cb conn_callbacks = {
	.connected = connected,
	.disconnected = disconnected,
	.le_param_req = on_conn_param_req,
};

int start_ble(void){
    bt_conn_cb_register(&conn_callbacks);
    k_work_schedule(&scan_start, K_MSEC(0));
    return 0;
}