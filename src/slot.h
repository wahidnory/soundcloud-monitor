#pragma once
// The way back to Clawdmeter: the flash's other app slot (README.md).

// Serial `slot`: which slot runs and whether the other one holds an app.
void slot_print(void);

// Make the other slot the boot slot and restart into it. Returns (false) only
// when refused; a refusal changes nothing.
bool slot_switch(void);
