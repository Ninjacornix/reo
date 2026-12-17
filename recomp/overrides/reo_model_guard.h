// SPDX-License-Identifier: GPL-3.0-only
// Model node tree guard (File #1 193260, File #2 1D4880: identical code).
//
// The routine rebuilds a model's node matrices and recurses into each node's
// child (+D0) and next sibling (+CC); the recursion is compiled inside that one
// function, so only its outer calls (the 1.0-scale wrapper's tail jump, File #1
// 193240 / File #2 1D4860, and the other callers) come through a registered
// override. In a File #1 v31 session a node list looped during a room load: the
// walk recursed through about 7 MB of guest memory as stack, wrecking it, and the
// game jumped to FFFFFFFF. The tree is walked here first; one that loops, points
// outside RAM or has more than MaxModelNodes nodes is not updated on that call and
// is reported ([MODEL-LOOP], always printed, capped) instead.
#pragma once
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "../../network/native/native_netcode.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace reo_model_guard {
constexpr uint32_t NodeChild = 0xD0, NodeSibling = 0xCC, NodeBytes = 0x110;
constexpr size_t MaxModelNodes = 4096;

template<void (*Original)(uint8_t*, R5900Context*, PS2Runtime*)>
void modelTree(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t root = GPR_U32(ctx, 4);
    thread_local std::vector<uint32_t> pending, seen;
    pending.assign(1, root);
    seen.clear();
    const char* problem = nullptr;
    uint32_t bad = 0;
    while (root && !pending.empty()) {
        const uint32_t node = pending.back();
        pending.pop_back();
        if (node < 0x100000u || node > 0x2000000u - NodeBytes || (node & 3)) { problem = "node outside RAM"; bad = node; break; }
        if (seen.size() >= MaxModelNodes) { problem = "node list loops or is too long"; bad = node; break; }
        seen.push_back(node);
        uint32_t child, sibling;
        std::memcpy(&child, rdram + node + NodeChild, 4);
        std::memcpy(&sibling, rdram + node + NodeSibling, 4);
        if (child) pending.push_back(child);
        if (sibling) pending.push_back(sibling);
    }
    if (!problem) {
        Original(rdram, ctx, runtime);
        return;
    }
    static unsigned lines = 0;
    if (lines < 20) {
        ++lines;
        std::vector<uint32_t> sorted(seen);
        std::sort(sorted.begin(), sorted.end());
        const auto repeat = std::adjacent_find(sorted.begin(), sorted.end());
        std::fprintf(stderr, "[MODEL-LOOP] t_us=%llu %s: root=%08x caller=%08x a1=%08x nodes=%zu at=%08x "
                     "repeated=%08x sp=%08x; this model is not updated on this call\n",
                     (unsigned long long)reo_network::native::nowUs(), problem, root, GPR_U32(ctx, 31),
                     GPR_U32(ctx, 5), seen.size(), bad, repeat != sorted.end() ? *repeat : 0u, GPR_U32(ctx, 29));
    }
    ctx->pc = GPR_U32(ctx, 31);
}
} // namespace reo_model_guard
