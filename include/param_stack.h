#ifndef PARAM_STACK_H
#define PARAM_STACK_H

int param_stack_get_sub(struct bt_gatt_subscribe_params **data);
int param_stack_free_sub(struct bt_gatt_subscribe_params *data);
int param_stack_get_discover(struct bt_gatt_discover_params **data);
int param_stack_free_discover(struct bt_gatt_discover_params *data);

#endif // PARAM_STACK_H