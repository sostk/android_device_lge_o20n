# Standby

"Standby" in the TV settings (`tuning/`) says what the power button does. "Panel dark" is what webOS does for "Screen off" (hwcomposer/Standby.cpp), Android runs on. Off by default, not tried on the TV yet. "Deep standby" is only there with `androidboot.o20n.sleep=1 o20n_standby.allow_sleep=1` and not finished: the panel stays on. "Switch off after" needs `lg1k.ucom_off=1`.
