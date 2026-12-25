// SPDX-License-Identifier: MIT
//
// A plug-in for QEMU 7.x user mode, one guest thread: counts the guest's instructions between two marker functions, and
// with profile=FILE writes how many ran at each address, for tools/profile.py.
//   qemu-arm -plugin ./count.so,begin=ADDRESS,end=ADDRESS[,profile=FILE] ...
#include <qemu-plugin.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

#define SPAN (1u << 20) /* halfwords from the lowest address of the program: 2 MiB */
static uint64_t count, start, sum, most, calls, begin_pc, end_pc, low;
static uint64_t *at;
static const char *file;

static void mark(unsigned int cpu, void *user)
{
    (void)cpu;
    if (user) {
        start = count;
        return;
    }
    const uint64_t cost = count - start;
    sum += cost;
    if (cost > most) most = cost;
    ++calls;
}

static void translate(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
    (void)id;
    const size_t n = qemu_plugin_tb_n_insns(tb);
    for (size_t i = 0; i < n; ++i) {
        struct qemu_plugin_insn *insn = qemu_plugin_tb_get_insn(tb, i);
        const uint64_t pc = qemu_plugin_insn_vaddr(insn);
        if (pc == begin_pc || pc == end_pc)
            qemu_plugin_register_vcpu_insn_exec_cb(insn, mark, QEMU_PLUGIN_CB_NO_REGS, pc == begin_pc ? &start : NULL);
        qemu_plugin_register_vcpu_insn_exec_inline(insn, QEMU_PLUGIN_INLINE_ADD_U64, &count, 1);
        if (at) {
            const uint64_t slot = pc >= low && (pc - low) / 2 < SPAN - 1 ? (pc - low) / 2 : SPAN - 1;
            qemu_plugin_register_vcpu_insn_exec_inline(insn, QEMU_PLUGIN_INLINE_ADD_U64, &at[slot], 1);
        }
    }
}

static void report(qemu_plugin_id_t id, void *user)
{
    (void)id;
    (void)user;
    if (calls)
        fprintf(stderr, "instructions average %.0f most %" PRIu64 " calls %" PRIu64 "\n", (double)sum / calls, most, calls);
    if (!at) return;
    FILE *f = fopen(file, "w");
    if (!f) return;
    for (uint32_t i = 0; i < SPAN; ++i)
        if (at[i]) fprintf(f, "%" PRIx64 " %" PRIu64 "\n", i == SPAN - 1 ? 0 : low + 2 * (uint64_t)i, at[i]);
    fclose(f);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
    (void)info;
    for (int i = 0; i < argc; ++i) {
        if (!strncmp(argv[i], "begin=", 6)) begin_pc = strtoull(argv[i] + 6, NULL, 16);
        if (!strncmp(argv[i], "end=", 4)) end_pc = strtoull(argv[i] + 4, NULL, 16);
        if (!strncmp(argv[i], "profile=", 8)) file = strdup(argv[i] + 8);
    }
    if (!begin_pc || !end_pc || begin_pc == end_pc) return -1;
    low = 0x10000;
    if (file) at = calloc(SPAN, sizeof *at);
    qemu_plugin_register_vcpu_tb_trans_cb(id, translate);
    qemu_plugin_register_atexit_cb(id, report, NULL);
    return 0;
}
