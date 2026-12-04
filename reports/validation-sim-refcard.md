# RailGuard validation report: sim (refcard)

35 measurements, 0 outside limits. Simulated board: these numbers check the firmware logic, not real hardware.

| Test | Measurement | Value | Limit | Result |
|---|---|---:|---|---|
| identity | identity fields | 4  | = 4 | pass |
| rails_are_off_at_rest | P3V3 while off | 0 mV | < 10% of nominal | pass |
| rails_are_off_at_rest | P1V8 while off | 0 mV | < 10% of nominal | pass |
| rails_are_off_at_rest | P0V8 while off | 0 mV | < 10% of nominal | pass |
| power_up_sequence | time to all rails good | 52 ms | <= 500 | pass |
| power_up_sequence | P3V3 ramp to power-good | 12 ms | < 50 | pass |
| power_up_sequence | P3V3 good -> P1V8 enable | 10 ms | = 10 | pass |
| power_up_sequence | P1V8 ramp to power-good | 12 ms | < 50 | pass |
| power_up_sequence | P1V8 good -> P0V8 enable | 5 ms | = 5 | pass |
| power_up_sequence | P0V8 ramp to power-good | 12 ms | < 50 | pass |
| power_up_sequence | P3V3 settled voltage | 3298 mV | 2970..3630 | pass |
| power_up_sequence | P1V8 settled voltage | 1799 mV | 1620..1980 | pass |
| power_up_sequence | P0V8 settled voltage | 799 mV | 720..880 | pass |
| power_down_is_reverse_order | P0V8 off -> P1V8 off | 5 ms | = 5 | pass |
| power_down_is_reverse_order | P1V8 off -> P3V3 off | 5 ms | = 5 | pass |
| soak_power_cycles | power cycles completed | 200  | = 200 | pass |
| soak_power_cycles | faults during soak | 0  | = 0 | pass |
| soak_power_cycles | power-up time spread | 0 ms | <= 2 | pass |
| undervoltage_shuts_everything_down | P0V8 voltage at trip | 400 mV | < 695 | pass |
| undervoltage_shuts_everything_down | rails dropped in the tick the fault latched | 1  | = 1 | pass |
| undervoltage_shuts_everything_down | sag to shutdown | 3 ms | <= 4 | pass |
| overvoltage_trips | P3V3 voltage at trip | 3960 mV | > 3630 | pass |
| rail_that_never_starts_times_out | P1V8 gave up after | 50 ms | = 50 | pass |
| over_temperature_trips | temperature at trip | 89.9 C | >= 85.0 | pass |
| emergency_stop | e-stop to shutdown | 1 ms | <= 1 | pass |
| heartbeat_watchdog | silence before shutdown | 200 ms | 200 +/- 2 | pass |
| bad_input_is_rejected_cleanly | malformed lines rejected with the right code | 11  | = 11 | pass |
| telemetry_statistics | P3V3 min-to-max over 200 ms | 0 mV | <= 165 | pass |
| telemetry_statistics | P1V8 min-to-max over 200 ms | 0 mV | <= 90 | pass |
| telemetry_statistics | P0V8 min-to-max over 200 ms | 0 mV | <= 40 | pass |
| noise_does_not_cause_false_trips | false trips in 3 s with +/-40 mV noise | 0  | = 0 | pass |
| fan_control | temperature reading | 30.0 C | -20..100 | pass |
| fan_control | fan duty at 30.0 C | 20.0 % | 20.0 +/- 1 | pass |
| fan_control | fan duty at 52.5 C | 59.7 % | 60.0 +/- 1 | pass |
| fan_control | fan duty at 76.0 C | 100.0 % | 100.0 +/- 1 | pass |
