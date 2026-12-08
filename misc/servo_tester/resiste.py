from itertools import product

VFB = 1.2
BASES = [1.0, 1.2, 1.5, 1.8, 2.2, 2.7, 3.3, 3.9, 4.7, 5.6, 6.8, 8.2]

RS = BASES + [10*e for e in BASES] + [100*e for e in BASES] 

def para(r1, r2):
  return 1 / (1/r1 + 1/r2)

def v_out(rh, rl):
    vout = VFB*(1 + rh/rl)
    return vout


def test(v_cible, tolerance):
    for rh, rl1, rl2 in product(RS, RS, RS):
        rl = para(rl1, rl2)
        if (not 180 < rl < 360) or (rh + rl > 1000):
            continue
        v = v_out(rh, rl)
        if abs(v_cible - v) < tolerance:
            print(rh, rl1, rl2, v)


