//
// SPDX-License-Identifier: Apache-2.0
//
#pragma once

#include <memory>
#include <C2Component.h>
#include <util/C2InterfaceHelper.h>

namespace android {
std::shared_ptr<C2Component> createLgAvcDec(const std::shared_ptr<C2ReflectorHelper>& helper, c2_node_id_t id);
std::shared_ptr<C2ComponentInterface> createLgAvcDecInterface(const std::shared_ptr<C2ReflectorHelper>& helper, c2_node_id_t id);
}
