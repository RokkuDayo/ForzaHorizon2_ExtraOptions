# The power model of Engine Power.
#
# This file is the source of src/model.zig. After a change, make the Zig file again:
#
#     python gen_model.py /path/to/zig
#
# py2many translates a small part of Python. Keep to these rules.
#
# 1. Do not add a docstring at the top of this file.
# 2. Do not annotate a local variable.
# 3. Do not write "-> None".
# 4. Divide or take a remainder only with unsigned integers.
# 5. Do not mix a list element and a converted number in one expression.
#
# Units are N*m and kW. Curve entry i holds the value at i * 100 rpm.
from ctypes import c_uint32
from typing import List


def add_part_gain(parts: float, scale: float) -> float:
    return parts + (scale - 1.0)


def total_gain(parts: float) -> float:
    return 1.0 + parts


def turbo_gain(max_scale: float, cooler: float, rob: float) -> float:
    return (max_scale - 1.0) * cooler + (rob - 1.0)


def charger_gain(cooler: float, zero_scale: float, rob: float) -> float:
    return cooler * zero_scale + rob - 2.0


def charger_slope(cooler: float, zero_scale: float, redline_scale: float) -> float:
    return cooler * (redline_scale - zero_scale)


def to_hp(kw: float) -> float:
    return kw * 1.34102


def engine_usable(values: float, scale: float, redline: float) -> bool:
    return values >= 3.0 and scale > 0.0 and redline >= 1000.0


def outranks(hp_a: float, id_a: float, hp_b: float, id_b: float) -> bool:
    return hp_a > hp_b or (hp_a == hp_b and id_a < id_b)


def lerp(low: float, high: float, frac: float) -> float:
    return low + (high - low) * frac


def sample_peaks(curve: List[float], last: c_uint32, first_rpm: c_uint32, last_rpm: c_uint32,
                 redline: float, ts: float, a: float, c: float, s: float, out: List[float]):
    """Write the best kW, its rpm, the best N*m and its rpm to out. An rpm of 0 means no sample.

    The curve holds NaN where the database has no value. A sample with NaN never wins.
    """
    best_kw = -1.0e300
    best_nm = -1.0e300
    kw_rpm = 0.0
    nm_rpm = 0.0
    rpm = first_rpm
    while float(rpm) <= redline and rpm <= last_rpm:
        low = rpm // 100
        if low > last:
            low = last
        high = low + 1
        if high > last:
            high = last
        value = lerp(curve[low], curve[high], float(rpm % 100) / 100.0)
        torque = ts * value * (a + c + s * (float(rpm) / redline))
        power = torque * float(rpm) * 0.00010471975511965977
        if power > best_kw:
            best_kw = power
            kw_rpm = float(rpm)
        if torque > best_nm:
            best_nm = torque
            nm_rpm = float(rpm)
        rpm += 50
    out[0] = best_kw
    out[1] = kw_rpm
    out[2] = best_nm
    out[3] = nm_rpm
