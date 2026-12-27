# Second pass of the recompiler (POPTB_LOCALS=1): guest registers, flags and the x87 stack live in C locals instead
# of the CPU structure, and are written back only around calls. The C compiler can then keep them in real registers.
import re, collections

REGS = ('eax', 'ecx', 'edx', 'ebx', 'esp', 'ebp', 'esi', 'edi', 'fsw')
W_RE = re.compile(r'R->(%s) (?:[+\-&|^]|<<|>>)?=(?!=)' % '|'.join(REGS))
U_RE = re.compile(r'R->(%s)\b' % '|'.join(REGS))
CALL_RE = re.compile(r'\b(f_[0-9a-f]+|dispatch)\(R((?:, .*?)?)\);( return;)?')
REP_RE = re.compile(r'\b(rep_(?:movs|stos|scas|cmps)|do_lods)\(R, (\d)(?:, (\d))?\);')
FP_RE = re.compile(r'\bfpush\(R, |\bfpop\(R\)|\bST\((\d)\)|\bfstsw\(R\)')
BAD_FP = ('fnsave(', 'frstor(', 'fxam(', 'R->ftop')


class Item:
    __slots__ = ('a', 'last', 'code', 'succ', 'dep')


def paren_end(s, i):
    """index of the ')' closing the parenthesis that is open at s[i-1]"""
    d = 1
    while d:
        if s[i] == '(': d += 1
        elif s[i] == ')': d -= 1
        i += 1
    return i - 1


def is_fp(code): return any(k in code for k in ('ST(', 'fpush(', 'fpop(', 'fstsw(')) or any(k in code for k in BAD_FP)


class Locals:
    def __init__(self, inline_ftol=True):
        self.net = {}            # x87 stack effect of every function (-1: returns a double); only a guess, see fp()
        self.ftol = set()
        self.inline_ftol = inline_ftol
        self.stats = collections.Counter(); self.fcmp = False

    # ---- x87 ----
    def fp_walk(self, code, k, used=None):
        """rewrites x87 accesses for the relative stack depth k; returns (code, depth after it)"""
        out = []; i = 0
        while True:
            m = FP_RE.search(code, i)
            c = CALL_RE.search(code, i)
            if c and (not m or c.start() < m.start()):
                if c.group(3):   # tail call: does not continue here
                    out.append(code[i:c.end()]); i = c.end(); continue
                out.append(code[i:c.start()]); i = c.end()
                name = c.group(1)
                if name in self.ftol and self.inline_ftol:
                    out.append('{ int64_t v_ = ftol_(st%s); R->eax = (uint32_t)v_; R->edx = (uint32_t)(v_ >> 32); }' % self.n(k, used))
                    out[-2] = re.sub(r'PUSH\(0x[0-9a-f]+u\); $', '', out[-2])
                    k += 1
                else:
                    k2 = k + self.net.get(name, 0)
                    out.append('@CALL%d,%d@%s' % (k, k2, c.group(0)))
                    k = k2
                continue
            if not m: break
            out.append(code[i:m.start()])
            t = m.group(0)
            if t.startswith('fpush'):
                e = paren_end(code, m.end())
                assert code[e + 1] == ';'
                x, k_ = self.fp_walk(code[m.end():e], k, used)
                assert k_ == k
                k -= 1
                out.append('st%s = %s' % (self.n(k, used), x)); i = e + 1
            elif t.startswith('fpop'):
                k += 1; i = m.end()
            elif t.startswith('fstsw'):
                out.append('((R->fsw & ~0x3800u) | (((T + %du) & 7) << 11))' % (k & 7)); i = m.end()
            else:
                out.append('st%s' % self.n(k + int(m.group(1)), used)); i = m.end()
        out.append(code[i:])
        return ''.join(out), k

    def n(self, k, used):
        if used is not None: used.add(k)
        return ('m%d' % -k) if k < 0 else str(k)

    def fp_depths(self, items, index, entry):
        """relative x87 depth at every instruction, or None when the paths disagree"""
        dep = {entry: 0}; work = [entry]; used = set(); ret = None
        while work:
            a = work.pop()
            it = items[index[a]]
            _, k = self.fp_walk(it.code, dep[a], used)
            if it.succ is None: ret = k if 'return;' in it.code and 'dispatch' not in it.code else ret
            for t in it.succ or ():
                if t not in index: continue
                if t in dep:
                    if dep[t] != k: return None, None, None
                else:
                    dep[t] = k; work.append(t)
        if used and (max(used) - min(used) > 7 or max(used) > 7 or min(used) < -8): return None, None, None
        return dep, used, ret

    # ---- comparisons ----
    def compares(self, body, regs, targets):
        """fcom + fnstsw ax + test ah, mask: the two values are kept and compared where the result is used"""
        SAVE = 'R->fsw = fsw; '; LOAD = 'fsw = R->fsw; '
        SW = re.compile(r'\(\(fsw & ~0x3800u\) \| \(\(\(T \+ \d+u\) & 7\) << 11\)\)')
        new = []
        for it, c in body:
            c = SW.sub('fsw_of(fca, fcb)', c.replace(SAVE, '').replace(LOAD, '').replace('fcom_l(fsw, ', 'fcom_v(fca, fcb, '))
            if re.search(r'\bfsw\b', c): self.stats['compares kept'] += 1; return
            new.append(c)
        if not any('fcom_v(' in c for c in new): return
        T = re.compile(r'uint32_t a = \(\(eax >> 8\) & 0xffu\), b = 0x(41|1|40)u; uint32_t r = \(a & b\) & 0xffu; ')
        for i, c in enumerate(new):
            if 'fsw_of(' not in c or not c.startswith('eax ='): continue
            j = i + 1
            m = T.search(new[j]) if j < len(new) else None
            if not m or body[j][0].a in targets: self.stats['compares by flags'] += 1; continue
            k = {'41': 'FT41', '1': 'FT01', '40': 'FT40'}[m.group(1)] + '(fca, fcb)'
            new[j] = new[j].replace('if ((r & 0xffu) == 0)', 'if (%s)' % k).replace('if ((r & 0xffu) != 0)', 'if (!%s)' % k)
            if 'C.cc_op = ' in new[j]:
                new[j] += ' ft = %s;' % k
                for n in range(j + 1, min(j + 6, len(new))):   # instructions put between the test and the jump
                    if body[n][0].a in targets or 'C.cc_op =' in new[n] or 'fcom_v(' in new[n]: break
                    if 'cond(&C, 4)' in new[n] or 'cond(&C, 5)' in new[n]:
                        new[n] = new[n].replace('cond(&C, 4)', '(ft)').replace('cond(&C, 5)', '(!ft)'); break
            self.stats['compares direct'] += 1
        for i, (it, _) in enumerate(body): body[i] = (it, new[i])
        regs.remove('fsw'); self.fcmp = True

    # ---- whole function ----
    def rewrite(self, entry, items, live_entry, flags_out, dry=False):
        index = {it.a: i for i, it in enumerate(items)}
        fp = any(is_fp(it.code) for it in items)
        dep = used = None
        if fp and not any(b in it.code for it in items for b in BAD_FP):
            dep, used, ret = self.fp_depths(items, index, entry)
            if ret is not None: self.net['f_%x' % entry] = ret
            else: self.net.pop('f_%x' % entry, None)
        if dry: return None
        if fp: self.stats['x87 functions'] += 1
        if fp and dep is None: self.stats['x87 in memory'] += 1
        if dep is None: used = set()
        slots = sorted(used)
        names = {k: 'st' + self.n(k, None) for k in slots}
        # rewritten x87 first: it introduces register writes (inlined ftol)
        code = []
        for it in items:
            if dep is not None:
                d = dep.get(it.a, 0)      # unreachable instructions: any depth
                c, k = self.fp_walk(it.code, d)
            else: c, k = it.code, 0
            code.append((c, k))
        allregs = {m for c, _ in code for m in U_RE.findall(c)}
        if any(re.search(r'\b(PUSH|POP)\(', c) for c, _ in code): allregs.add('esp')
        for c, _ in code:
            if REP_RE.search(c): allregs |= {'eax', 'ecx', 'esi', 'edi'}
            if 'DIV32(' in c: allregs |= {'eax', 'edx'}
        has_call = any(CALL_RE.search(c) for c, _ in code)

        def writes(c):
            w = set(W_RE.findall(c))
            if 'PUSH(' in c or 'POP(' in c: w.add('esp')
            if 'fcom_set(' in c: w.add('fsw')
            if 'DIV32(' in c: w |= {'eax', 'edx'}   # results written inside the macro
            if REP_RE.search(c): w |= {'eax', 'ecx', 'esi', 'edi'}   # string instructions
            for k, n in names.items():
                if re.search(r'\b%s =(?!=)' % n, c): w.add(k)
            return w
        full = lambda c: 'rt_cpuid(' in c or any(not m.group(3) for m in CALL_RE.finditer(c))
        # registers that may differ from the CPU structure before each instruction
        for c, _ in code:
            for m in re.finditer(r'\b([A-Z_]+\d*)\(', c): assert m.group(1) in ('PUSH', 'POP', 'CCOP', 'YIELD', 'FPR', 'ST', 'IDIV32', 'DIV32', 'TR', 'CALL'), m.group(1)
        succ = [[index[t] for t in it.succ or () if t in index] for it in items]
        W = [writes(c) for c, _ in code]
        F = [full(c) for c, _ in code]
        REP = [bool(REP_RE.search(c)) for c, _ in code]
        dirty = [set() for _ in items]
        work = list(range(len(items)))
        inq = set(work)
        while work:
            i = work.pop(); inq.discard(i)
            o = set() if F[i] else dirty[i] | W[i]
            for j in succ[i]:
                if not o <= dirty[j]:
                    dirty[j] |= o
                    if j not in inq: work.append(j); inq.add(j)
        if any('fcom_set(' in c for c, _ in code): allregs.add('fsw')
        regs = [r for r in REGS if r in allregs]

        def save(d, k):
            s = ''.join('R->%s = %s; ' % (r, r) for r in regs if r in d)
            if dep is not None:
                s += 'R->ftop = (T + %du) & 7; ' % (k & 7)
                s += ''.join('R->st[(T + %du) & 7] = %s; ' % (j & 7, names[j]) for j in slots if j in d and j >= k)
            return s

        def load(k):
            s = ''.join('%s = R->%s; ' % (r, r) for r in regs)
            if dep is not None:
                s += 'T = R->ftop - (%d); ' % k
                s += ''.join('%s = R->st[(T + %du) & 7]; ' % (names[j], j & 7) for j in slots)
            return s
        flsave = 'R->cc_op = C.cc_op; R->cc_a = C.cc_a; R->cc_b = C.cc_b; R->cc_res = C.cc_res; R->cc_cf = C.cc_cf; R->cc_of = C.cc_of; '
        flload = 'C.cc_op = R->cc_op; C.cc_a = R->cc_a; C.cc_b = R->cc_b; C.cc_res = R->cc_res; C.cc_cf = R->cc_cf; C.cc_of = R->cc_of; '
        targets = set()
        for i, it in enumerate(items): targets.update(int(x, 16) for x in re.findall(r'goto L_([0-9a-f]+)', it.code))
        body = []
        for i, it in enumerate(items):
            c, k = code[i]
            d = dirty[i] | W[i]
            c = c.replace('R->cc_', 'C.cc_')
            c = re.sub(r'\b(cond|get_cf|get_flags|set_flags|rt_rol|rt_ror|rt_rcl|rt_rcr)\(R\b', r'\1(&C', c)
            c = U_RE.sub(r'\1', c)
            c = re.sub(r'\bfcom_set\(R, ', 'fcom_l(fsw, ', c)
            c = re.sub(r'\bfist\(R, ', 'fist_(R, ', c)

            def rep(m):
                fn, sz, r = m.group(1), m.group(2), m.group(3)
                if fn == 'do_lods': return 'LODS_(%s);' % sz
                if r == '0' and fn in ('rep_movs', 'rep_stos'): return '%s_(%s);' % (fn[4:].upper(), sz)
                fl = fn in ('rep_scas', 'rep_cmps')
                return ('R->eax = eax; R->ecx = ecx; R->esi = esi; R->edi = edi; ' + (flsave if fl else '') + m.group(0) +
                        ' ecx = R->ecx; esi = R->esi; edi = R->edi; ' + (flload if fl else ''))
            c = REP_RE.sub(rep, c)
            c = re.sub(r'\brt_cpuid\(R\);', lambda m: save(d, k) + 'rt_cpuid(R); ' + load(k), c)
            c = re.sub(r'\brt_trap\(', lambda m: 'R->esp = esp; rt_trap(' if 'esp' in regs else 'rt_trap(', c)
            # returns first, then calls (their own return is part of the match)
            parts = []; pos = 0
            RX = re.compile(r'(?:@CALL(-?\d+),(-?\d+)@)?(?:%s)|\breturn;' % CALL_RE.pattern)
            for m in RX.finditer(c):
                parts.append(c[pos:m.start()]); pos = m.end()
                if m.group(0) == 'return;':
                    parts.append(save(d, k) + (flsave if flags_out else '') + 'return;'); continue
                k1 = int(m.group(1)) if m.group(1) else (dep.get(it.a, 0) if dep is not None else 0)
                k2 = int(m.group(2)) if m.group(2) else k1
                name, arg, tail = m.group(3), m.group(4), m.group(5)
                pre = ''
                if arg: pre = 'uint32_t t_ = %s; ' % arg[2:]; arg = ', t_'
                call = '%s(R%s);' % (name, arg)
                if tail: parts.append('{ %s%s%s%s return; }' % (pre, save(d, k1), flsave if flags_out else '', call))
                else: parts.append('{ %s%s%s %s%s}' % (pre, save(d, k1), call, load(k2), flload if flags_out else ''))
            parts.append(c[pos:])
            c = ''.join(parts)
            assert '@CALL' not in c, c
            body.append((it, c))
        if 'fsw' in regs: self.compares(body, regs, targets)
        out = ['void f_%x(CPU *R) {' % entry, '  uint8_t *const M = MEM; CPU C;']
        if regs: out.append('  uint32_t ' + ', '.join('%s = R->%s' % (r, r) for r in regs) + ';')
        if self.fcmp: out.append('  fpt fca = 0, fcb = 0; int ft = 0;'); self.fcmp = False
        if dep is not None:
            out.append('  uint32_t T = R->ftop;')
            if slots: out.append('  fpt ' + ', '.join('%s = R->st[(T + %du) & 7]' % (names[j], j & 7) for j in slots) + ';')
        if live_entry: out.append('  ' + flload)
        if items[0].a != entry: out.append('  goto L_%x;' % entry); targets.add(entry)
        prev = None; lines = []
        for it, c in body:
            if prev is not None and prev != it.a: lines.append((None, '  goto L_%x;' % prev)); targets.add(prev)
            lines.append((it.a, '  { ' + c + ' }' if c else ''))
            prev = None if it.succ is None or it.dep == 'jmp' else it.last
        if prev is not None: lines.append((None, '  goto L_%x;' % prev)); targets.add(prev)
        for a, t in lines:
            if a in targets: out.append('L_%x:;' % a)
            if t: out.append(t)
        out.append('}')
        return out
