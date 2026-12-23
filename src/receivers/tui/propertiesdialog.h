#pragma once
#include "collectors/inventory/device.h"
#include <final/final.h>
// TODO: implement Previous/Next device navigation for TUI
void showProperties(const Device &device, finalcut::FWidget *parent);
