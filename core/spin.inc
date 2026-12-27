extern "C" i32 nes_spin(Nes *s, u32 pc0, u64 sig,
                        i32 t) { // pc0 = loop head, reached twice with the same registers sig
  u32 a = sig & 0xFF, x = sig >> 8 & 0xFF, y = sig >> 16 & 0xFF, sp = sig >> 24 & 0xFF,
      nz = sig >> 32 & 0xFFFF, fc = sig >> 48 & 1, fv = sig >> 49 & 1, pc = pc0;
  i32 lim = s->ev, c = 0;
  (void)sp;
  if (s->cov)
    return t;
  auto B = [&](u32 q) -> int {
    return q >= 0x8000 ? s->pg[q >> 13][q & 0x1FFF] : q < 0x2000 ? s->ram[q & 0x7FF] : -1;
  };
  for (int n = 0; n < 90; n++) {
    const int op = B(pc);
    if (op < 0)
      return t;
    const int b1 = B(pc + 1), b2 = B(pc + 2);
    int m = -1, len = 2, cy = 0;
    if (b1 < 0 || b2 < 0)
      return t;
    auto mem = [&](u32 q) {
      if (q == 0x2002) {
        if (!s->vblClr && (s->stat & 0x80))
          return -1;
        if (s->vblClr) {
          ppuSync(s, t - s->fst + s->skip, true);
          i32 h = s0next(s, t - s->fst);
          if (h != INT32_MAX && h + s->fst - s->skip < lim)
            lim = h + s->fst - s->skip;
          if (!s->qn) {
            ovSync(s, t - s->fst + s->skip);
            if (!(s->stat & 0x20) && s->ovl < 240) {
              h = ovNext(s, lim - s->fst + s->skip);
              if (h != INT32_MAX && h + s->fst - s->skip < lim)
                lim = h + s->fst - s->skip;
            }
          }
        }
        if (s->w)
          return -1;
        return (int)((s->stat & 0xE0) | (s->ob & 0x1F));
      }
      return B(q);
    };
    bool br = false, take = false;
    switch (op) {
    case 0x4C: {
      const u32 q = b1 | b2 << 8;
      c += 9;
      pc = q;
      goto next;
    }
    case 0xEA:
      pc++;
      c += 6;
      goto next;
    case 0x18:
      fc = 0;
      pc++;
      c += 6;
      goto next;
    case 0x38:
      fc = 1;
      pc++;
      c += 6;
      goto next;
    case 0xE8:
      x = (x + 1) & 0xFF;
      NZ(x);
      pc++;
      c += 6;
      goto next;
    case 0xCA:
      x = (x - 1) & 0xFF;
      NZ(x);
      pc++;
      c += 6;
      goto next;
    case 0xC8:
      y = (y + 1) & 0xFF;
      NZ(y);
      pc++;
      c += 6;
      goto next;
    case 0x88:
      y = (y - 1) & 0xFF;
      NZ(y);
      pc++;
      c += 6;
      goto next;
    case 0x85:
    case 0x86:
    case 0x84:
      if (s->ram[b1] != (op == 0x85 ? a : op == 0x86 ? x : y))
        return t;
      pc += 2;
      c += 9;
      goto next; // a write that changes nothing
    case 0x10:
      br = true;
      take = !FN;
      break;
    case 0x30:
      br = true;
      take = FN;
      break;
    case 0x50:
      br = true;
      take = !fv;
      break;
    case 0x70:
      br = true;
      take = fv;
      break;
    case 0x90:
      br = true;
      take = !fc;
      break;
    case 0xB0:
      br = true;
      take = fc;
      break;
    case 0xD0:
      br = true;
      take = !FZ;
      break;
    case 0xF0:
      br = true;
      take = FZ;
      break;
    case 0xA9:
    case 0xA2:
    case 0xA0:
    case 0xC9:
    case 0xE0:
    case 0xC0:
    case 0x29:
    case 0x09:
    case 0x49:
      m = b1;
      cy = 2;
      break;
    case 0xA5:
    case 0xA6:
    case 0xA4:
    case 0xC5:
    case 0xE4:
    case 0xC4:
    case 0x25:
    case 0x05:
    case 0x45:
    case 0x24:
      m = s->ram[b1];
      cy = 3;
      break;
    case 0xB5:
      m = s->ram[(b1 + x) & 0xFF];
      cy = 4;
      break;
    case 0xAD:
    case 0xAE:
    case 0xAC:
    case 0xCD:
    case 0xEC:
    case 0xCC:
    case 0x2D:
    case 0x0D:
    case 0x4D:
    case 0x2C:
      m = mem(b1 | b2 << 8);
      len = 3;
      cy = 4;
      break;
    case 0xBD: {
      const u32 q = ((b1 | b2 << 8) + x) & 0xFFFF;
      m = mem(q);
      len = 3;
      cy = 4 + ((b1 + x) >> 8);
      break;
    }
    case 0xB9: {
      const u32 q = ((b1 | b2 << 8) + y) & 0xFFFF;
      m = mem(q);
      len = 3;
      cy = 4 + ((b1 + y) >> 8);
      break;
    }
    default:
      return t;
    }
    if (br) {
      c += 6;
      pc = (pc + 2) & 0xFFFF;
      if (take) {
        const u32 q = (pc + (signed char)b1) & 0xFFFF;
        c += ((q ^ pc) & 0xFF00) ? 6 : 3;
        pc = q;
      }
      goto next;
    }
    if (m < 0)
      return t;
    c += cy * 3;
    pc += len;
    switch (op) {
    case 0xA9:
    case 0xA5:
    case 0xB5:
    case 0xAD:
    case 0xBD:
    case 0xB9:
      a = m;
      NZ(a);
      break;
    case 0xA2:
    case 0xA6:
    case 0xAE:
      x = m;
      NZ(x);
      break;
    case 0xA0:
    case 0xA4:
    case 0xAC:
      y = m;
      NZ(y);
      break;
    case 0xC9:
    case 0xC5:
    case 0xCD:
      CMP(a, (u32)m);
      break;
    case 0xE0:
    case 0xE4:
    case 0xEC:
      CMP(x, (u32)m);
      break;
    case 0xC0:
    case 0xC4:
    case 0xCC:
      CMP(y, (u32)m);
      break;
    case 0x29:
    case 0x25:
    case 0x2D:
      a &= m;
      NZ(a);
      break;
    case 0x09:
    case 0x05:
    case 0x0D:
      a |= m;
      NZ(a);
      break;
    case 0x49:
    case 0x45:
    case 0x4D:
      a ^= m;
      NZ(a);
      break;
    case 0x24:
    case 0x2C:
      BIT_((u32)m);
      break;
    }
  next:
    if (pc == pc0) {
      const u64 g =
          a | x << 8 | y << 16 | (u64)sp << 24 | (u64)nz << 32 | (u64)fc << 48 | (u64)fv << 49 | (u64)1 << 63;
      if (g != sig || c <= 0)
        return t;
      const i32 k = (lim - 1 - t) / c - 1;
      return k > 0 ? t + k * c : t;
    }
  }
  return t;
}
