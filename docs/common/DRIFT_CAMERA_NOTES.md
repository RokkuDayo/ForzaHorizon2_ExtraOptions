# Drift camera

On enables chase and cockpit. Driver enables cockpit alone. Hood and bumper stay native.
Both cameras measure the horizontal angle between the car and its velocity once per update.
The response fades in from 6 to 20 degrees and from 2 to 4 m/s, then fades out between
90 and 120 degrees to avoid following reverse travel. Once the angle response reaches half strength, both cameras retain peak influence
for 0.55 seconds after dropping below half, then release at three units per second.
The signed heading, low-speed fade and reverse fade stay live throughout.
Wheel contact and tire slip are
unused, including in flight. Chase smooths spring activation and caps heading influence
at the current motion weight. Cockpit keeps its own spring and recovery.
Run tests/test_drift_parity.py with the combined test DLL to compare all three adapters.
