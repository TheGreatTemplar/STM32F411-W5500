"""Exercise the actual MCU cycle scheduler with deterministic bus and DWT models."""
from pathlib import Path
p = Path(__file__).with_name("run_arm_tests.py").resolve()
scope = {"__file__": str(p)}
exec(p.read_text(encoding="utf-8").split('uc, symbols = load_image(root / "build/adc_web.axf")')[0], scope)
uc, symbols = scope["load_image"](p.parent.parent / "build/cycle_test.axf")
uc.mem_map(0xE0000000, 0x10000)
result = scope["call"](uc, symbols["test_entry"], timeout=10000000, count=100000000)
assert result == 0, f"Cycle scheduler failed at C line {result}"
print("Cycle scheduler: selected order, gap/start periods, wrap, bounds, busy, overlap stop, I2C NACK, UART TC drain/error passed")
