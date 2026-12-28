"""AOT Pixel Bender (.pbj) bytecode -> C transpiler for FlashPorter.

Scans embedded .pbj bytecode buffers (magic 0xA5 0x01 0x00 0x00 0x00 0xA4) and emits
tight native C pixel loops registered with flash/pbj.c (Pbj_registerAot) at startup.
Includes generic optimizations:
  - Symbolic tracking of _OutCoord + constant offsets so sampleNearest uses pure
    integer pixel coordinates (px + dx, py + dy) with zero float<->int conversions.
  - Running coordX += 1.0f instead of per-pixel (float)px conversions.
  - Interior vs border unswitching with hoisted per-row pointers when all inputs match
    output dimensions: zero per-pixel bounds checks and zero row multiplies in the interior.
  - Pure float32 and float64/mixed fast paths using PBJ_RESTRICT pointers.
Any kernel that uses an uncommon/unsupported opcode is safely skipped so flash/pbj.c's
generic bytecode interpreter executes it instead.
"""
import re
import struct

PBJ_MAGIC = b"\xa5\x01\x00\x00\x00\xa4"


def is_pbj(data):
    return isinstance(data, (bytes, bytearray)) and len(data) >= 6 and bytes(data[:6]) == PBJ_MAGIC


def pbj_hash64(data):
    h = 0xcbf29ce484222325
    mask = 0xFFFFFFFFFFFFFFFF
    for b in data:
        h = ((h ^ b) * 0x100000001b3) & mask
    return h


def _read_cstr(data, pos):
    end = data.find(b"\x00", pos)
    if end < 0:
        return None, len(data)
    return data[pos:end].decode("utf-8", errors="replace"), end + 1


def _type_count(ptype):
    if 0x01 <= ptype <= 0x04:
        return ptype
    if ptype == 0x05:
        return 4
    if ptype == 0x06:
        return 9
    if ptype == 0x07:
        return 16
    if 0x08 <= ptype <= 0x0B:
        return ptype - 0x07
    if 0x0D <= ptype <= 0x10:
        return ptype - 0x0C
    return 1


def parse_pbj(data):
    """Parse PBJ v1 header and instruction bytes -> dict or None."""
    n = len(data)
    if n < 6:
        return None
    pos = 0
    kernel_name = ""
    inputs = {}
    params = []
    out_coord = None
    dst = None
    while pos < n:
        op = data[pos]
        if op < 0xA0 or op > 0xA5:
            break
        pos += 1
        if op == 0xA5:
            if pos + 4 > n:
                return None
            pos += 4
        elif op == 0xA4:
            if pos + 2 > n:
                return None
            nlen = struct.unpack_from("<H", data, pos)[0]
            pos += 2
            if pos + nlen > n:
                return None
            kernel_name = data[pos:pos + nlen].decode("utf-8", errors="replace")
            pos += nlen
        elif op in (0xA0, 0xA2):
            if pos + 2 > n:
                return None
            mtype = data[pos]
            pos += 1
            key, pos = _read_cstr(data, pos)
            if key is None:
                return None
            if mtype == 0x0C:
                val, pos = _read_cstr(data, pos)
                if val is None:
                    return None
            elif 0x01 <= mtype <= 0x07:
                cnt = _type_count(mtype)
                if pos + cnt * 4 > n:
                    return None
                pos += cnt * 4
            elif 0x08 <= mtype <= 0x0B:
                cnt = _type_count(mtype)
                if pos + cnt * 2 > n:
                    return None
                pos += cnt * 2
            elif 0x0D <= mtype <= 0x10:
                cnt = _type_count(mtype)
                if pos + cnt > n:
                    return None
                pos += cnt
            else:
                return None
        elif op == 0xA1:
            if pos + 6 > n:
                return None
            qual = data[pos]
            ptype = data[pos + 1]
            reg = struct.unpack_from("<H", data, pos + 2)[0]
            mask = data[pos + 4]
            pos += 5
            pname, pos = _read_cstr(data, pos)
            if pname is None:
                return None
            is_int = bool(reg & 0x8000) or ptype >= 0x08
            ridx = reg & 0x7FFF
            if pname == "_OutCoord":
                out_coord = (ridx, mask)
            elif qual == 2:
                dst = (ridx, mask, _type_count(ptype))
            elif qual == 1:
                params.append({
                    "name": pname,
                    "ptype": ptype,
                    "reg": ridx,
                    "mask": mask,
                    "is_int": is_int,
                    "count": _type_count(ptype),
                })
        elif op == 0xA3:
            if pos + 3 > n:
                return None
            tidx = data[pos]
            tch = data[pos + 1]
            pos += 2
            tname, pos = _read_cstr(data, pos)
            if tname is None:
                return None
            inputs[tidx] = (tname, tch)
    if dst is None or dst[2] <= 0 or dst[2] > 4:
        return None
    rem = n - pos
    if rem % 8 != 0:
        return None
    ops = [data[pos + i:pos + i + 8] for i in range(0, rem, 8)]
    return {
        "name": kernel_name,
        "inputs": inputs,
        "params": params,
        "out_coord": out_coord,
        "dst": dst,
        "ops": ops,
    }


def _mask_comps(mask):
    return [c for c in range(4) if (mask & (8 >> c)) != 0]


def _cfloat(v):
    if v != v:
        return "0.0f"
    s = "%.9g" % v
    if "." not in s and "e" not in s and "E" not in s:
        s += ".0"
    return s + "f"


def _reg_var(is_int, idx, comp):
    return "%s%d_%d" % ("i" if is_int else "f", idx, comp)


def _int_offset(val):
    if val != val:
        return None
    iv = int(val)
    if float(iv) == val and -1024 <= iv <= 1024:
        return iv
    return None


def _analyze_symbolic_coords(parsed):
    """Track symbolic float register values across instructions to detect exact integer
    _OutCoord + (dx, dy) offsets at every sampleNearest instruction."""
    sym = {}
    if parsed["out_coord"] is not None:
        oc_reg, oc_mask = parsed["out_coord"]
        oc_comps = _mask_comps(oc_mask)
        if len(oc_comps) >= 1:
            sym[(oc_reg, oc_comps[0])] = ("cx", 0.0)
        if len(oc_comps) >= 2:
            sym[(oc_reg, oc_comps[1])] = ("cy", 0.0)

    sample_offsets = {}
    branch_stack = []
    for pc, ins in enumerate(parsed["ops"]):
        op = ins[0]
        if op == 0x00:
            continue
        if op == 0x34:
            branch_stack.append((dict(sym), None))
            continue
        if op == 0x35:
            before, _ = branch_stack[-1]
            branch_stack[-1] = (before, dict(sym))
            sym = dict(before)
            continue
        if op == 0x36:
            before, after_then = branch_stack.pop()
            merged = {}
            other = after_then if after_then is not None else before
            for k, v in sym.items():
                if other.get(k) == v:
                    merged[k] = v
            sym = merged
            continue

        draw = struct.unpack_from("<H", ins, 1)[0]
        d_int = bool(draw & 0x8000)
        di = draw & 0x7FFF
        dinfo = ins[3]
        dmask = (dinfo >> 4) & 0xF
        slen = (dinfo & 3) + 1
        dcomps = _mask_comps(dmask)
        if not dcomps:
            continue

        if op == 0x32:
            fv = struct.unpack_from(">f", ins, 4)[0]
            if not d_int:
                for c in dcomps:
                    sym[(di, c)] = ("const", fv)
            continue
        if op == 0x33:
            continue

        sraw = struct.unpack_from("<H", ins, 4)[0]
        s_int = bool(sraw & 0x8000)
        si = sraw & 0x7FFF
        swiz = ins[6]
        scomps = [(swiz >> 6) & 3, (swiz >> 4) & 3, (swiz >> 2) & 3, swiz & 3]

        if op == 0x30:
            if not s_int:
                sx = sym.get((si, scomps[0]))
                sy = sym.get((si, scomps[1]))
                if sx is not None and sy is not None and sx[0] == "cx" and sy[0] == "cy":
                    dx = _int_offset(sx[1])
                    dy = _int_offset(sy[1])
                    if dx is not None and dy is not None:
                        sample_offsets[pc] = (dx, dy)
            if not d_int:
                for c in dcomps:
                    sym.pop((di, c), None)
            continue

        if op in (0x28, 0x29, 0x2A, 0x2B, 0x3B, 0x3C):
            continue

        if d_int:
            continue

        s_syms = []
        for k in range(max(len(dcomps), slen)):
            sc = scomps[k] if k < slen else scomps[0]
            s_syms.append(None if s_int else sym.get((si, sc)))

        if op == 0x1D:
            for k, c in enumerate(dcomps):
                if s_syms[k] is not None:
                    sym[(di, c)] = s_syms[k]
                else:
                    sym.pop((di, c), None)
        elif op in (0x01, 0x02):
            sign = 1.0 if op == 0x01 else -1.0
            new_vals = []
            for k, c in enumerate(dcomps):
                a = sym.get((di, c))
                b = s_syms[k]
                nv = None
                if a is not None and b is not None:
                    if a[0] in ("cx", "cy") and b[0] == "const":
                        nv = (a[0], a[1] + sign * b[1])
                    elif op == 0x01 and a[0] == "const" and b[0] in ("cx", "cy"):
                        nv = (b[0], b[1] + a[1])
                    elif a[0] == "const" and b[0] == "const":
                        nv = ("const", a[1] + sign * b[1])
                new_vals.append((c, nv))
            for c, nv in new_vals:
                if nv is not None:
                    sym[(di, c)] = nv
                else:
                    sym.pop((di, c), None)
        else:
            for c in dcomps:
                sym.pop((di, c), None)
    return sample_offsets


def _row_var(idx_i, dy):
    tag = "p%d" % dy if dy > 0 else ("m%d" % (-dy) if dy < 0 else "0")
    return "in%dRow_%s" % (idx_i, tag)


def _emit_one_pixel(parsed, f_regs, i_regs, param_inits, sample_offsets,
                    in_types, out_type, interior, base_indent):
    """Emit statements for one pixel (px, py) with coordX, coordY already set.
    in_types: dict {input_idx: 'f32' | 'f64' | 'gen'}
    out_type: 'f32' | 'f64' | 'gen'
    interior: True when all sample_offsets are guaranteed in-bounds and row pointers exist.
    """
    ops = parsed["ops"]
    dst_reg, dst_mask, dst_ch = parsed["dst"]
    dst_comps = _mask_comps(dst_mask)
    lines = []
    pad0 = "\t" * base_indent

    for (ridx, comp) in sorted(f_regs):
        init = param_inits.get((False, ridx, comp), "0.0f")
        lines.append("%sfloat %s = %s;" % (pad0, _reg_var(False, ridx, comp), init))
    for (ridx, comp) in sorted(i_regs):
        init = param_inits.get((True, ridx, comp), "0")
        lines.append("%sint32_t %s = %s;" % (pad0, _reg_var(True, ridx, comp), init))

    if parsed["out_coord"] is not None:
        oc_reg, oc_mask = parsed["out_coord"]
        oc_comps = _mask_comps(oc_mask)
        if len(oc_comps) >= 1:
            lines.append("%s%s = coordX;" % (pad0, _reg_var(False, oc_reg, oc_comps[0])))
        if len(oc_comps) >= 2:
            lines.append("%s%s = coordY;" % (pad0, _reg_var(False, oc_reg, oc_comps[1])))

    indent = base_indent
    for pc, ins in enumerate(ops):
        op = ins[0]
        pad = "\t" * indent
        if op == 0x00:
            continue
        if op == 0x34:
            sraw = struct.unpack_from("<H", ins, 4)[0]
            s_int = bool(sraw & 0x8000)
            si = sraw & 0x7FFF
            sc = (ins[6] >> 6) & 3
            cond = _reg_var(s_int, si, sc)
            lines.append("%sif (%s != %s) {" % (pad, cond, "0" if s_int else "0.0f"))
            indent += 1
            continue
        if op == 0x35:
            indent -= 1
            lines.append("%s} else {" % ("\t" * indent))
            indent += 1
            continue
        if op == 0x36:
            indent -= 1
            lines.append("%s}" % ("\t" * indent))
            continue

        draw = struct.unpack_from("<H", ins, 1)[0]
        d_int = bool(draw & 0x8000)
        di = draw & 0x7FFF
        dinfo = ins[3]
        dmask = (dinfo >> 4) & 0xF
        slen = (dinfo & 3) + 1
        dcomps = _mask_comps(dmask)
        if not dcomps:
            continue

        if op == 0x32:
            fv = struct.unpack_from(">f", ins, 4)[0]
            lit = _cfloat(fv)
            for c in dcomps:
                lines.append("%s%s = %s;" % (pad, _reg_var(False, di, c), lit))
            continue
        if op == 0x33:
            iv = struct.unpack_from(">i", ins, 4)[0]
            for c in dcomps:
                lines.append("%s%s = %d;" % (pad, _reg_var(True, di, c), iv))
            continue

        sraw = struct.unpack_from("<H", ins, 4)[0]
        s_int = bool(sraw & 0x8000)
        si = sraw & 0x7FFF
        swiz = ins[6]
        scomps = [(swiz >> 6) & 3, (swiz >> 4) & 3, (swiz >> 2) & 3, swiz & 3]
        extra = ins[7]

        if op in (0x30, 0x31):
            sx = _reg_var(False, si, scomps[0])
            sy = _reg_var(False, si, scomps[1])
            off = sample_offsets.get(pc) if op == 0x30 else None
            itype = in_types.get(extra, "gen")
            if op == 0x30 and off is not None and itype in ("f32", "f64", "u32") and extra in parsed["inputs"]:
                dx, dy = off
                ch = parsed["inputs"][extra][1]
                if itype == "u32":
                    unpack = [
                        "(float)((_px >> 16) & 0xFFu) * (1.0f / 255.0f)",
                        "(float)((_px >> 8) & 0xFFu) * (1.0f / 255.0f)",
                        "(float)(_px & 0xFFu) * (1.0f / 255.0f)",
                        "(float)((_px >> 24) & 0xFFu) * (1.0f / 255.0f)",
                    ]
                    if interior:
                        rv = _row_var(extra, dy)
                        idx_expr = "px" if dx == 0 else ("px + %d" % dx if dx > 0 else "px - %d" % (-dx))
                        lines.append("%s{" % pad)
                        lines.append("%s\tuint32_t _px = %s[%s];" % (pad, rv, idx_expr))
                        for k, c in enumerate(dcomps):
                            lines.append("%s\t%s = %s;" % (pad, _reg_var(False, di, c), unpack[k]))
                        lines.append("%s}" % pad)
                    else:
                        ix_expr = "px" if dx == 0 else ("px + %d" % dx if dx > 0 else "px - %d" % (-dx))
                        iy_expr = "py" if dy == 0 else ("py + %d" % dy if dy > 0 else "py - %d" % (-dy))
                        lines.append("%s{" % pad)
                        lines.append("%s\tint32_t _ix = %s, _iy = %s;" % (pad, ix_expr, iy_expr))
                        lines.append("%s\tif ((uint32_t)_ix < (uint32_t)in%dW && (uint32_t)_iy < (uint32_t)in%dH) {" % (pad, extra, extra))
                        lines.append("%s\t\tuint32_t _px = in%dBuf[(size_t)_iy * (size_t)in%dW + (size_t)_ix];" % (pad, extra, extra))
                        for k, c in enumerate(dcomps):
                            lines.append("%s\t\t%s = %s;" % (pad, _reg_var(False, di, c), unpack[k]))
                        lines.append("%s\t} else {" % pad)
                        for k, c in enumerate(dcomps):
                            lines.append("%s\t\t%s = 0.0f;" % (pad, _reg_var(False, di, c)))
                        lines.append("%s\t}" % pad)
                        lines.append("%s}" % pad)
                else:
                    cast = "(float)" if itype == "f64" else ""
                    if interior:
                        rv = _row_var(extra, dy)
                        elem_off = dx * ch
                        idx_base = "px * %d" % ch if ch > 1 else "px"
                        if elem_off > 0:
                            ptr_expr = "%s + %s + %d" % (rv, idx_base, elem_off)
                        elif elem_off < 0:
                            ptr_expr = "%s + %s - %d" % (rv, idx_base, -elem_off)
                        else:
                            ptr_expr = "%s + %s" % (rv, idx_base)
                        ctype = "const float *" if itype == "f32" else "const double *"
                        lines.append("%s{" % pad)
                        lines.append("%s\t%s_p = %s;" % (pad, ctype, ptr_expr))
                        for k, c in enumerate(dcomps):
                            val = "%s_p[%d]" % (cast, k) if k < ch else ("1.0f" if k == 3 else "0.0f")
                            lines.append("%s\t%s = %s;" % (pad, _reg_var(False, di, c), val))
                        lines.append("%s}" % pad)
                    else:
                        ix_expr = "px" if dx == 0 else ("px + %d" % dx if dx > 0 else "px - %d" % (-dx))
                        iy_expr = "py" if dy == 0 else ("py + %d" % dy if dy > 0 else "py - %d" % (-dy))
                        ctype = "const float *" if itype == "f32" else "const double *"
                        pvar = "in%dBuf" % extra
                        lines.append("%s{" % pad)
                        lines.append("%s\tint32_t _ix = %s, _iy = %s;" % (pad, ix_expr, iy_expr))
                        lines.append("%s\tif ((uint32_t)_ix < (uint32_t)in%dW && (uint32_t)_iy < (uint32_t)in%dH) {" % (pad, extra, extra))
                        lines.append("%s\t\t%s_p = %s + ((size_t)_iy * (size_t)in%dW + (size_t)_ix) * %d;" % (pad, ctype, pvar, extra, ch))
                        for k, c in enumerate(dcomps):
                            val = "%s_p[%d]" % (cast, k) if k < ch else ("1.0f" if k == 3 else "0.0f")
                            lines.append("%s\t\t%s = %s;" % (pad, _reg_var(False, di, c), val))
                        lines.append("%s\t} else {" % pad)
                        for k, c in enumerate(dcomps):
                            lines.append("%s\t\t%s = 0.0f;" % (pad, _reg_var(False, di, c)))
                        lines.append("%s\t}" % pad)
                        lines.append("%s}" % pad)
            elif op == 0x30 and off is not None:
                dx, dy = off
                ix_expr = "px" if dx == 0 else ("px + %d" % dx if dx > 0 else "px - %d" % (-dx))
                iy_expr = "py" if dy == 0 else ("py + %d" % dy if dy > 0 else "py - %d" % (-dy))
                lines.append("%s{" % pad)
                lines.append("%s\tfloat _s[4] = {0.0f, 0.0f, 0.0f, 0.0f};" % pad)
                lines.append("%s\tif (%d < inputCount) {" % (pad, extra))
                lines.append("%s\t\tPbj_fetchPixel(&inputs[%d], %s, %s, _s);" % (pad, extra, ix_expr, iy_expr))
                lines.append("%s\t}" % pad)
                for k, c in enumerate(dcomps):
                    lines.append("%s\t%s = _s[%d];" % (pad, _reg_var(False, di, c), k))
                lines.append("%s}" % pad)
            else:
                fn = "Pbj_sampleNearest" if op == 0x30 else "Pbj_sampleLinear"
                lines.append("%s{" % pad)
                lines.append("%s\tfloat _s[4] = {0.0f, 0.0f, 0.0f, 0.0f};" % pad)
                lines.append("%s\tif (%d < inputCount) {" % (pad, extra))
                lines.append("%s\t\t%s(&inputs[%d], %s, %s, _s);" % (pad, fn, extra, sx, sy))
                lines.append("%s\t}" % pad)
                for k, c in enumerate(dcomps):
                    lines.append("%s\t%s = _s[%d];" % (pad, _reg_var(False, di, c), k))
                lines.append("%s}" % pad)
            continue

        def _s_expr(k, want_int):
            sc = scomps[k] if k < slen else scomps[0]
            v = _reg_var(s_int, si, sc)
            if want_int and not s_int:
                return "(int32_t)(%s)" % v
            if not want_int and s_int:
                return "(float)(%s)" % v
            return v

        alias = (d_int == s_int and di == si and len(dcomps) > 1)
        s_vals = []
        if alias:
            lines.append("%s{" % pad)
            tpad = pad + "\t"
            for k in range(max(len(dcomps), slen)):
                tn = "_t%d" % k
                if d_int:
                    lines.append("%sint32_t %s = %s;" % (tpad, tn, _s_expr(k, True)))
                else:
                    lines.append("%sfloat %s = %s;" % (tpad, tn, _s_expr(k, False)))
                s_vals.append(tn)
        else:
            tpad = pad
            for k in range(max(len(dcomps), slen)):
                s_vals.append(_s_expr(k, d_int))

        if op == 0x1D:
            for k, c in enumerate(dcomps):
                lines.append("%s%s = %s;" % (tpad, _reg_var(d_int, di, c), s_vals[k]))
        elif op == 0x1E:
            for k, c in enumerate(dcomps):
                lines.append("%s%s = (int32_t)(%s);" % (tpad, _reg_var(True, di, c), _s_expr(k, False)))
        elif op == 0x1F:
            for k, c in enumerate(dcomps):
                lines.append("%s%s = (float)(%s);" % (tpad, _reg_var(False, di, c), _s_expr(k, True)))
        elif op == 0x37:
            for k, c in enumerate(dcomps):
                lines.append("%s%s = (%s != 0.0f) ? 1 : 0;" % (tpad, _reg_var(True, di, c), _s_expr(k, False)))
        elif op == 0x38:
            for k, c in enumerate(dcomps):
                lines.append("%s%s = (%s != 0) ? 1.0f : 0.0f;" % (tpad, _reg_var(False, di, c), _s_expr(k, True)))
        elif op in (0x39, 0x3A):
            for k, c in enumerate(dcomps):
                lines.append("%s%s = (%s != 0) ? 1 : 0;" % (tpad, _reg_var(True, di, c), _s_expr(k, True)))
        elif op in (0x28, 0x29, 0x2A, 0x2B):
            cmp_op = {0x28: "==", 0x29: "!=", 0x2A: "<", 0x2B: "<="}[op]
            lhs = _reg_var(d_int, di, dcomps[0])
            rhs = _s_expr(0, d_int)
            lines.append("%si0_0 = (%s %s %s) ? 1 : 0;" % (tpad, lhs, cmp_op, rhs))
        elif op in (0x3B, 0x3C):
            terms = ["(%s == %s)" % (_reg_var(d_int, di, c), s_vals[k]) for k, c in enumerate(dcomps)]
            expr = " && ".join(terms)
            if op == 0x3C:
                expr = "!(%s)" % expr
            lines.append("%si0_0 = (%s) ? 1 : 0;" % (tpad, expr))
        elif op in (0x3D, 0x3E):
            terms = ["(%s != 0)" % _s_expr(k, True) for k in range(slen)]
            joiner = " || " if op == 0x3D else " && "
            lines.append("%s%s = (%s) ? 1 : 0;" % (tpad, _reg_var(True, di, dcomps[0]), joiner.join(terms)))
        elif op == 0x2C:
            for k, c in enumerate(dcomps):
                lines.append("%s%s = (%s == 0) ? 1 : 0;" % (tpad, _reg_var(True, di, c), s_vals[k]))
        elif op == 0x2D:
            for k, c in enumerate(dcomps):
                dv = _reg_var(True, di, c)
                lines.append("%s%s = (%s != 0 && %s != 0) ? 1 : 0;" % (tpad, dv, dv, s_vals[k]))
        elif op == 0x2E:
            for k, c in enumerate(dcomps):
                dv = _reg_var(True, di, c)
                lines.append("%s%s = (%s != 0 || %s != 0) ? 1 : 0;" % (tpad, dv, dv, s_vals[k]))
        elif op == 0x2F:
            for k, c in enumerate(dcomps):
                dv = _reg_var(True, di, c)
                lines.append("%s%s = ((%s != 0) ^ (%s != 0)) ? 1 : 0;" % (tpad, dv, dv, s_vals[k]))
        elif op == 0x23:
            sq = " + ".join("(%s * %s)" % (s_vals[k], s_vals[k]) for k in range(slen))
            lines.append("%s{ float _l = %s; float _inv = _l > 0.0f ? (1.0f / sqrtf(_l)) : 0.0f;" % (tpad, sq))
            for k, c in enumerate(dcomps):
                lines.append("%s\t%s = %s * _inv;" % (tpad, _reg_var(False, di, c), s_vals[k]))
            lines.append("%s}" % tpad)
        elif op == 0x24:
            sq = " + ".join("(%s * %s)" % (s_vals[k], s_vals[k]) for k in range(slen))
            lines.append("%s%s = sqrtf(%s);" % (tpad, _reg_var(False, di, dcomps[0]), sq))
        elif op == 0x25:
            terms = []
            for k in range(min(slen, len(dcomps))):
                dv = _reg_var(False, di, dcomps[k])
                terms.append("((%s - %s) * (%s - %s))" % (dv, s_vals[k], dv, s_vals[k]))
            lines.append("%s%s = sqrtf(%s);" % (tpad, _reg_var(False, di, dcomps[0]), " + ".join(terms) or "0.0f"))
        elif op == 0x26:
            terms = ["(%s * %s)" % (_reg_var(False, di, dcomps[k]), s_vals[k]) for k in range(min(slen, len(dcomps)))]
            lines.append("%s%s = %s;" % (tpad, _reg_var(False, di, dcomps[0]), " + ".join(terms) or "0.0f"))
        elif op == 0x27:
            ax = _reg_var(False, di, dcomps[0])
            ay = _reg_var(False, di, dcomps[1]) if len(dcomps) > 1 else "0.0f"
            az = _reg_var(False, di, dcomps[2]) if len(dcomps) > 2 else "0.0f"
            bx = s_vals[0]
            by = s_vals[1] if len(s_vals) > 1 else "0.0f"
            bz = s_vals[2] if len(s_vals) > 2 else "0.0f"
            lines.append("%s{ float _cx = %s * %s - %s * %s; float _cy = %s * %s - %s * %s; float _cz = %s * %s - %s * %s;"
                         % (tpad, ay, bz, az, by, az, bx, ax, bz, ax, by, ay, bx))
            lines.append("%s\t%s = _cx;" % (tpad, ax))
            if len(dcomps) > 1:
                lines.append("%s\t%s = _cy;" % (tpad, ay))
            if len(dcomps) > 2:
                lines.append("%s\t%s = _cz;" % (tpad, az))
            lines.append("%s}" % tpad)
        elif d_int:
            for k, c in enumerate(dcomps):
                dv = _reg_var(True, di, c)
                sv = s_vals[k]
                if op == 0x01:
                    lines.append("%s%s = %s + %s;" % (tpad, dv, dv, sv))
                elif op == 0x02:
                    lines.append("%s%s = %s - %s;" % (tpad, dv, dv, sv))
                elif op == 0x03:
                    lines.append("%s%s = %s * %s;" % (tpad, dv, dv, sv))
                elif op == 0x05:
                    lines.append("%s%s = %s != 0 ? %s / %s : 0;" % (tpad, dv, sv, dv, sv))
                elif op == 0x08:
                    lines.append("%s%s = %s != 0 ? %s %% %s : 0;" % (tpad, dv, sv, dv, sv))
                elif op == 0x09:
                    lines.append("%s%s = %s < %s ? %s : %s;" % (tpad, dv, dv, sv, dv, sv))
                elif op == 0x0A:
                    lines.append("%s%s = %s > %s ? %s : %s;" % (tpad, dv, dv, sv, dv, sv))
                elif op == 0x18:
                    lines.append("%s%s = %s < 0 ? -%s : %s;" % (tpad, dv, sv, sv, sv))
                elif op == 0x19:
                    lines.append("%s%s = %s > 0 ? 1 : (%s < 0 ? -1 : 0);" % (tpad, dv, sv, sv))
        else:
            for k, c in enumerate(dcomps):
                dv = _reg_var(False, di, c)
                sv = s_vals[k]
                if op == 0x01:
                    lines.append("%s%s += %s;" % (tpad, dv, sv))
                elif op == 0x02:
                    lines.append("%s%s -= %s;" % (tpad, dv, sv))
                elif op == 0x03:
                    lines.append("%s%s *= %s;" % (tpad, dv, sv))
                elif op == 0x04:
                    lines.append("%s%s = 1.0f / %s;" % (tpad, dv, sv))
                elif op == 0x05:
                    lines.append("%s%s /= %s;" % (tpad, dv, sv))
                elif op == 0x06:
                    lines.append("%s%s = atan2f(%s, %s);" % (tpad, dv, dv, sv))
                elif op == 0x07:
                    lines.append("%s%s = powf(%s, %s);" % (tpad, dv, dv, sv))
                elif op == 0x08:
                    lines.append("%s%s = %s - %s * floorf(%s / %s);" % (tpad, dv, dv, sv, dv, sv))
                elif op == 0x09:
                    lines.append("%s%s = %s < %s ? %s : %s;" % (tpad, dv, dv, sv, dv, sv))
                elif op == 0x0A:
                    lines.append("%s%s = %s > %s ? %s : %s;" % (tpad, dv, dv, sv, dv, sv))
                elif op == 0x0B:
                    lines.append("%s%s = %s < %s ? 0.0f : 1.0f;" % (tpad, dv, sv, dv))
                elif op == 0x0C:
                    lines.append("%s%s = sinf(%s);" % (tpad, dv, sv))
                elif op == 0x0D:
                    lines.append("%s%s = cosf(%s);" % (tpad, dv, sv))
                elif op == 0x0E:
                    lines.append("%s%s = tanf(%s);" % (tpad, dv, sv))
                elif op == 0x0F:
                    lines.append("%s%s = asinf(%s);" % (tpad, dv, sv))
                elif op == 0x10:
                    lines.append("%s%s = acosf(%s);" % (tpad, dv, sv))
                elif op == 0x11:
                    lines.append("%s%s = atanf(%s);" % (tpad, dv, sv))
                elif op == 0x12:
                    lines.append("%s%s = expf(%s);" % (tpad, dv, sv))
                elif op == 0x13:
                    lines.append("%s%s = exp2f(%s);" % (tpad, dv, sv))
                elif op == 0x14:
                    lines.append("%s%s = logf(%s);" % (tpad, dv, sv))
                elif op == 0x15:
                    lines.append("%s%s = log2f(%s);" % (tpad, dv, sv))
                elif op == 0x16:
                    lines.append("%s%s = sqrtf(%s);" % (tpad, dv, sv))
                elif op == 0x17:
                    lines.append("%s%s = 1.0f / sqrtf(%s);" % (tpad, dv, sv))
                elif op == 0x18:
                    lines.append("%s%s = fabsf(%s);" % (tpad, dv, sv))
                elif op == 0x19:
                    lines.append("%s%s = %s > 0.0f ? 1.0f : (%s < 0.0f ? -1.0f : 0.0f);" % (tpad, dv, sv, sv))
                elif op == 0x1A:
                    lines.append("%s%s = floorf(%s);" % (tpad, dv, sv))
                elif op == 0x1B:
                    lines.append("%s%s = ceilf(%s);" % (tpad, dv, sv))
                elif op == 0x1C:
                    lines.append("%s%s = %s - floorf(%s);" % (tpad, dv, sv, sv))

        if alias:
            lines.append("%s}" % pad)

    out_exprs = []
    for c in range(4):
        if c < dst_ch and c < len(dst_comps):
            out_exprs.append(_reg_var(False, dst_reg, dst_comps[c]))
        else:
            out_exprs.append("1.0f" if c == 3 else "0.0f")

    if out_type == "u32":
        lines.append("%s{" % pad0)
        lines.append("%s\tfloat _r = %s; _r = _r < 0.0f ? 0.0f : (_r > 1.0f ? 1.0f : _r);" % (pad0, out_exprs[0]))
        lines.append("%s\tfloat _g = %s; _g = _g < 0.0f ? 0.0f : (_g > 1.0f ? 1.0f : _g);" % (pad0, out_exprs[1] if dst_ch > 1 else "0.0f"))
        lines.append("%s\tfloat _b = %s; _b = _b < 0.0f ? 0.0f : (_b > 1.0f ? 1.0f : _b);" % (pad0, out_exprs[2] if dst_ch > 2 else "0.0f"))
        if dst_ch > 3:
            lines.append("%s\tfloat _a = outTransparent ? (%s) : 1.0f; _a = _a < 0.0f ? 0.0f : (_a > 1.0f ? 1.0f : _a);" % (pad0, out_exprs[3]))
        else:
            lines.append("%s\tfloat _a = 1.0f;" % pad0)
        lines.append("%s\toutRow[px] = ((uint32_t)(_a * 255.0f + 0.5f) << 24) | ((uint32_t)(_r * 255.0f + 0.5f) << 16) | ((uint32_t)(_g * 255.0f + 0.5f) << 8) | (uint32_t)(_b * 255.0f + 0.5f);" % pad0)
        lines.append("%s}" % pad0)
    elif out_type in ("f32", "f64"):
        ctype = "float *" if out_type == "f32" else "double *"
        cast = "(double)" if out_type == "f64" else ""
        lines.append("%s{" % pad0)
        lines.append("%s\t%s_op = outRow + (size_t)px * %d;" % (pad0, ctype, dst_ch))
        for c in range(dst_ch):
            lines.append("%s\t_op[%d] = %s%s;" % (pad0, c, cast, out_exprs[c]))
        lines.append("%s}" % pad0)
    else:
        lines.append("%s{" % pad0)
        lines.append("%s\tfloat _out[4] = {%s};" % (pad0, ", ".join(out_exprs)))
        lines.append("%s\tPbj_writePixel(out, px, py, _out);" % pad0)
        lines.append("%s}" % pad0)
    return lines


def _emit_specialized_loops(parsed, f_regs, i_regs, param_inits, sample_offsets,
                            fast_inputs, in_types, out_type, all_const_samples):
    """Emit the outer py/px loops for one typed specialization (e.g. f32->f32, f64->f64, f64->f32).
    When all_const_samples is True and all inputs match outW x outH, splits each interior row
    into [0..padL) border, [padL..outW-padR) branchless row-pointer interior, [outW-padR..outW) border.
    """
    dst_ch = parsed["dst"][2]
    lines = []
    out_ctype = {"f32": "float * PBJ_RESTRICT", "f64": "double * PBJ_RESTRICT", "u32": "uint32_t * PBJ_RESTRICT"}[out_type]
    out_stride_ch = 1 if out_type == "u32" else dst_ch
    lines.append("\t\t%s outBuf = out->%s;" % (out_ctype, out_type))
    if out_type == "u32":
        lines.append("\t\tconst bool outTransparent = out->transparent;")
        lines.append("\t\t(void)outTransparent;")
    for idx_i in fast_inputs:
        it = in_types[idx_i]
        in_ctype = {"f32": "const float * PBJ_RESTRICT", "f64": "const double * PBJ_RESTRICT", "u32": "const uint32_t * PBJ_RESTRICT"}[it]
        lines.append("\t\t%s in%dBuf = inputs[%d].%s;" % (in_ctype, idx_i, idx_i, it))
        lines.append("\t\tconst int32_t in%dW = inputs[%d].width;" % (idx_i, idx_i))
        lines.append("\t\tconst int32_t in%dH = inputs[%d].height;" % (idx_i, idx_i))

    # Determine padding and per-input dy offsets used for interior fast path
    input_dys = {idx_i: set() for idx_i in fast_inputs}
    pad_l = pad_r = pad_t = pad_b = 0
    if all_const_samples and fast_inputs:
        for pc, (dx, dy) in sample_offsets.items():
            idx_i = parsed["ops"][pc][7]
            if idx_i in input_dys:
                input_dys[idx_i].add(dy)
            if dx < 0 and -dx > pad_l:
                pad_l = -dx
            if dx > 0 and dx > pad_r:
                pad_r = dx
            if dy < 0 and -dy > pad_t:
                pad_t = -dy
            if dy > 0 and dy > pad_b:
                pad_b = dy

    can_interior = (all_const_samples and bool(fast_inputs) and pad_l <= 4 and pad_r <= 4 and pad_t <= 4 and pad_b <= 4)
    if can_interior:
        same_sz = " && ".join("in%dW == outW && in%dH == outH" % (i, i) for i in fast_inputs)
        lines.append("\t\tconst bool sameSize = (%s);" % same_sz)
        lines.append("\t\tfor (int32_t py = 0; py < outH; py++) {")
        lines.append("\t\t\tconst float coordY = (float)py + 0.5f;")
        lines.append("\t\t\t%s outRow = outBuf + (size_t)py * (size_t)outW * %d;" % (out_ctype, out_stride_ch))
        lines.append("\t\t\tif (sameSize && py >= %d && py < outH - %d && outW > %d) {" % (pad_t, pad_b, pad_l + pad_r))
        for idx_i in fast_inputs:
            it = in_types[idx_i]
            ch = 1 if it == "u32" else parsed["inputs"][idx_i][1]
            in_ctype = {"f32": "const float * PBJ_RESTRICT", "f64": "const double * PBJ_RESTRICT", "u32": "const uint32_t * PBJ_RESTRICT"}[it]
            for dy in sorted(input_dys[idx_i]):
                py_expr = "py" if dy == 0 else ("py + %d" % dy if dy > 0 else "py - %d" % (-dy))
                lines.append("\t\t\t\t%s %s = in%dBuf + (size_t)(%s) * (size_t)outW * %d;" % (in_ctype, _row_var(idx_i, dy), idx_i, py_expr, ch))
        if pad_l > 0:
            lines.append("\t\t\t\t{")
            lines.append("\t\t\t\t\tfloat coordX = 0.5f;")
            lines.append("\t\t\t\t\tfor (int32_t px = 0; px < %d; px++, coordX += 1.0f) {" % pad_l)
            lines += _emit_one_pixel(parsed, f_regs, i_regs, param_inits, sample_offsets, in_types, out_type, False, 6)
            lines.append("\t\t\t\t\t}")
            lines.append("\t\t\t\t}")
        lines.append("\t\t\t\t{")
        lines.append("\t\t\t\t\tfloat coordX = %s;" % _cfloat(pad_l + 0.5))
        lines.append("\t\t\t\t\tconst int32_t pxEnd = outW - %d;" % pad_r)
        lines.append("\t\t\t\t\tfor (int32_t px = %d; px < pxEnd; px++, coordX += 1.0f) {" % pad_l)
        lines += _emit_one_pixel(parsed, f_regs, i_regs, param_inits, sample_offsets, in_types, out_type, True, 6)
        lines.append("\t\t\t\t\t}")
        lines.append("\t\t\t\t}")
        if pad_r > 0:
            lines.append("\t\t\t\t{")
            lines.append("\t\t\t\t\tconst int32_t pxStart = outW - %d;" % pad_r)
            lines.append("\t\t\t\t\tfloat coordX = (float)pxStart + 0.5f;")
            lines.append("\t\t\t\t\tfor (int32_t px = pxStart; px < outW; px++, coordX += 1.0f) {")
            lines += _emit_one_pixel(parsed, f_regs, i_regs, param_inits, sample_offsets, in_types, out_type, False, 6)
            lines.append("\t\t\t\t\t}")
            lines.append("\t\t\t\t}")
        lines.append("\t\t\t} else {")
        lines.append("\t\t\t\tfloat coordX = 0.5f;")
        lines.append("\t\t\t\tfor (int32_t px = 0; px < outW; px++, coordX += 1.0f) {")
        lines += _emit_one_pixel(parsed, f_regs, i_regs, param_inits, sample_offsets, in_types, out_type, False, 5)
        lines.append("\t\t\t\t}")
        lines.append("\t\t\t}")
        lines.append("\t\t}")
    else:
        lines.append("\t\tfor (int32_t py = 0; py < outH; py++) {")
        lines.append("\t\t\tconst float coordY = (float)py + 0.5f;")
        lines.append("\t\t\tfloat coordX = 0.5f;")
        lines.append("\t\t\t%s outRow = outBuf + (size_t)py * (size_t)outW * %d;" % (out_ctype, out_stride_ch))
        lines.append("\t\t\tfor (int32_t px = 0; px < outW; px++, coordX += 1.0f) {")
        lines += _emit_one_pixel(parsed, f_regs, i_regs, param_inits, sample_offsets, in_types, out_type, False, 4)
        lines.append("\t\t\t}")
        lines.append("\t\t}")
    return lines


# Supported opcodes in AOT C emission (matrix ops 0x20..0x22 fall back to generic interpreter)
_SUPPORTED_OPS = set(range(0x00, 0x20)) | set(range(0x23, 0x3F))


def translate_kernel(data, index=0):
    """Translate one PBJ binary into (hash64, fn_name, c_source) or None."""
    parsed = parse_pbj(data)
    if parsed is None:
        return None
    ops = parsed["ops"]

    f_regs = set()
    i_regs = set()
    used_inputs = set()
    sample_pcs = []
    has_linear = False
    if parsed["out_coord"] is not None:
        oc_reg, oc_mask = parsed["out_coord"]
        for c in _mask_comps(oc_mask)[:2]:
            f_regs.add((oc_reg, c))
    dst_reg, dst_mask, dst_ch = parsed["dst"]
    dst_comps = _mask_comps(dst_mask)
    for c in dst_comps[:dst_ch]:
        f_regs.add((dst_reg, c))
    for p in parsed["params"]:
        if p["ptype"] in (0x05, 0x06, 0x07):
            return None
        for c in _mask_comps(p["mask"]):
            if p["is_int"]:
                i_regs.add((p["reg"], c))
            else:
                f_regs.add((p["reg"], c))

    depth = 0
    for pc, ins in enumerate(ops):
        op = ins[0]
        if op not in _SUPPORTED_OPS:
            return None
        if op == 0x34:
            depth += 1
            sraw = struct.unpack_from("<H", ins, 4)[0]
            si = sraw & 0x7FFF
            sc = (ins[6] >> 6) & 3
            (i_regs if (sraw & 0x8000) else f_regs).add((si, sc))
            continue
        if op == 0x35:
            if depth <= 0:
                return None
            continue
        if op == 0x36:
            if depth <= 0:
                return None
            depth -= 1
            continue
        if op == 0x00:
            continue
        if op in (0x28, 0x29, 0x2A, 0x2B, 0x3B, 0x3C):
            i_regs.add((0, 0))
        draw = struct.unpack_from("<H", ins, 1)[0]
        d_int = bool(draw & 0x8000)
        di = draw & 0x7FFF
        dinfo = ins[3]
        dmask = (dinfo >> 4) & 0xF
        slen = (dinfo & 3) + 1
        dcomps = _mask_comps(dmask)
        for c in dcomps:
            (i_regs if d_int else f_regs).add((di, c))
        if op in (0x32, 0x33):
            continue
        sraw = struct.unpack_from("<H", ins, 4)[0]
        s_int = bool(sraw & 0x8000)
        si = sraw & 0x7FFF
        swiz = ins[6]
        scomps = [(swiz >> 6) & 3, (swiz >> 4) & 3, (swiz >> 2) & 3, swiz & 3]
        if op == 0x30:
            used_inputs.add(ins[7])
            sample_pcs.append(pc)
        elif op == 0x31:
            used_inputs.add(ins[7])
            has_linear = True
        need_s = 2 if op in (0x30, 0x31) else max(slen, len(dcomps))
        for k in range(need_s):
            sc = scomps[k] if k < slen or op in (0x30, 0x31) else scomps[0]
            (i_regs if s_int else f_regs).add((si, sc))
    if depth != 0:
        return None

    sample_offsets = _analyze_symbolic_coords(parsed)
    all_const_samples = (not has_linear) and all(pc in sample_offsets for pc in sample_pcs)
    h = pbj_hash64(data)
    safe = re.sub(r"[^A-Za-z0-9_]", "_", parsed["name"] or "kernel")
    fn_name = "pbj_aot_%d_%s_%08x" % (index, safe, h & 0xFFFFFFFF)

    lines = [
        "static void %s(const PbjInput *inputs, int32_t inputCount," % fn_name,
        "\tconst PbjParam *params, int32_t paramCount, PbjOutput *out)",
        "{",
        "\t(void)inputs; (void)inputCount; (void)params; (void)paramCount;",
    ]

    param_inits = {}
    for pidx, p in enumerate(parsed["params"]):
        pcomps = _mask_comps(p["mask"])
        for k, c in enumerate(pcomps):
            key = (p["is_int"], p["reg"], c)
            pvar = "p_%d_%d" % (pidx, k)
            if p["is_int"]:
                lines.append("\tconst int32_t %s = paramCount > %d ? params[%d].i[%d] : 0;" % (pvar, pidx, pidx, k))
            else:
                lines.append("\tconst float %s = paramCount > %d ? params[%d].f[%d] : 0.0f;" % (pvar, pidx, pidx, k))
            param_inits[key] = pvar

    lines.append("\tconst int32_t outW = out->width;")
    lines.append("\tconst int32_t outH = out->height;")

    fast_inputs = sorted(i for i in used_inputs if i in parsed["inputs"])
    can_fast = (len(fast_inputs) == len(used_inputs))
    if can_fast:
        # Emit clean typed fast paths: all-u32 (BitmapData/ShaderFilter), all-f32, all-f64, all-f64 -> f32
        specs = [
            ({i: "u32" for i in fast_inputs}, "u32"),
            ({i: "f32" for i in fast_inputs}, "f32"),
            ({i: "f64" for i in fast_inputs}, "f64"),
        ]
        if fast_inputs:
            specs.append(({i: "f64" for i in fast_inputs}, "f32"))
        for in_types, out_type in specs:
            if out_type == "u32":
                conds = ["out->u32 != NULL"]
            else:
                conds = ["out->%s != NULL" % out_type, "out->channels == %d" % dst_ch]
            for idx_i in fast_inputs:
                ch = parsed["inputs"][idx_i][1]
                it = in_types[idx_i]
                if it == "u32":
                    conds.append("(%d < inputCount && inputs[%d].u32 != NULL)" % (idx_i, idx_i))
                else:
                    conds.append("(%d < inputCount && inputs[%d].%s != NULL && inputs[%d].channels == %d)" % (idx_i, idx_i, it, idx_i, ch))
            lines.append("\tif (%s) {" % " && ".join(conds))
            lines += _emit_specialized_loops(parsed, f_regs, i_regs, param_inits, sample_offsets,
                                             fast_inputs, in_types, out_type, all_const_samples)
            lines.append("\t\treturn;")
            lines.append("\t}")

    # General fallback (BitmapData, mixed f32/f64 inputs, boxed Array, paged ByteArray)
    lines.append("\tfor (int32_t py = 0; py < outH; py++) {")
    lines.append("\t\tconst float coordY = (float)py + 0.5f;")
    lines.append("\t\tfloat coordX = 0.5f;")
    lines.append("\t\tfor (int32_t px = 0; px < outW; px++, coordX += 1.0f) {")
    lines += _emit_one_pixel(parsed, f_regs, i_regs, param_inits, sample_offsets, {}, "gen", False, 3)
    lines.append("\t\t}")
    lines.append("\t}")
    lines.append("}")
    return h, fn_name, "\n".join(lines)


def emit_aot_c(pbj_entries):
    """Build pbj_aot.c source from [(bytes, label), ...]. Returns None if no kernels translated."""
    seen = set()
    fns = []
    bodies = []
    for _idx, (data, label) in enumerate(pbj_entries):
        if not is_pbj(data):
            continue
        h = pbj_hash64(data)
        if h in seen:
            continue
        res = translate_kernel(data, len(fns))
        if res is None:
            continue
        h, fn_name, body = res
        seen.add(h)
        fns.append((h, fn_name, label))
        bodies.append("/* %s (hash 0x%016x) */\n%s" % (label, h, body))
    if not fns:
        return None
    out = [
        "/* Generated by as2c (pbj2c.py) from embedded Pixel Bender (.pbj) kernels. Do not edit. */",
        '#include "../game.h"',
        "#include <math.h>",
        "#if defined(_MSC_VER)",
        "#define PBJ_RESTRICT __restrict",
        "#else",
        "#define PBJ_RESTRICT __restrict__",
        "#endif",
        "",
    ]
    out += [b + "\n" for b in bodies]
    out.append("void As3_pbjAotInit(void)")
    out.append("{")
    for h, fn_name, _label in fns:
        out.append("\tPbj_registerAot(0x%016xULL, %s);" % (h, fn_name))
    out.append("}")
    return "\n".join(out) + "\n"
