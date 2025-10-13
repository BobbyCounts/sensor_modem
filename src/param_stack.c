#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include "zephyr/bluetooth/gatt.h"

#define MAX_ITEMS 25

static struct bt_gatt_subscribe_params sub_params[MAX_ITEMS];
static struct bt_gatt_discover_params discover_params[MAX_ITEMS];

K_STACK_DEFINE(sub_stack, MAX_ITEMS);
K_STACK_DEFINE(discover_stack, MAX_ITEMS);

static int param_stack_init(void)
{
    // Push to stacks
    int i;
    for(i = 0; i < MAX_ITEMS; i++){
        k_stack_push(&sub_stack, (stack_data_t)&sub_params[i]);
        k_stack_push(&discover_stack, (stack_data_t)&discover_params[i]);
    }
    return 0;
}

int param_stack_get_sub(struct bt_gatt_subscribe_params **data)
{
    return k_stack_pop(&sub_stack, (stack_data_t*)data, K_NO_WAIT);
}

int param_stack_free_sub(struct bt_gatt_subscribe_params *data)
{
    return k_stack_push(&sub_stack, (stack_data_t)data);
}

int param_stack_get_discover(struct bt_gatt_discover_params **data)
{
    return k_stack_pop(&discover_stack, (stack_data_t*)data, K_NO_WAIT);
}

int param_stack_free_discover(struct bt_gatt_discover_params *data)
{
    return k_stack_push(&discover_stack, (stack_data_t)data);
}


SYS_INIT(param_stack_init, APPLICATION, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);