//
//  AnyJSON.hpp (HarmonyOS compatibility shim)
//
//  TODO: Remove this shim once nitro-core supports the OpenHarmony libc++ 15
//  toolchain (https://github.com/Zcating/nitro/issues/2).
//
//  Nitro core constructs `AnyJSON` from a `std::string` in
//  `JSIConverter+AnyJSON.hpp`, which relies on C++20 parenthesized aggregate
//  initialization. The OpenHarmony clang/libc++ toolchain does not support it,
//  so this shim adds the explicit constructor while keeping the same layout.
//

#pragma once

#include <string>
#include <utility>

namespace margelo::nitro {

struct AnyJSON {
  std::string stringRepresentation;

  AnyJSON() = default;
  AnyJSON(std::string value) : stringRepresentation(std::move(value)) {}

  friend bool operator==(const AnyJSON& lhs, const AnyJSON& rhs) {
    return lhs.stringRepresentation == rhs.stringRepresentation;
  }
};

} // namespace margelo::nitro
