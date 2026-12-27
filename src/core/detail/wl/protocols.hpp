// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
// All generated Wayland protocol headers used by libliui.
#include <wayland-client.h>

#include "cursor-shape-v1-client.h"
#include "color-management-v1-client.h"
#include "ext-background-effect-v1-client.h"
#include "fractional-scale-v1-client.h"
#include "pointer-constraints-unstable-v1-client.h"
#include "presentation-time-client.h"
#include "primary-selection-unstable-v1-client.h"
#include "relative-pointer-unstable-v1-client.h"
#include "tablet-v2-client.h"
#include "text-input-unstable-v3-client.h"
#include "viewporter-client.h"
#include "xdg-activation-v1-client.h"
#include "xdg-decoration-unstable-v1-client.h"
#include "xdg-shell-client.h"
#include "xdg-toplevel-icon-v1-client.h"
// The layer-shell header names a parameter "namespace".
#define namespace namespace_
#include "wlr-layer-shell-unstable-v1-client.h"
#undef namespace
