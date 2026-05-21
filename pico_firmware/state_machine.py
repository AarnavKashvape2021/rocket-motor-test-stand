"""
Top-level state machine. Processes commands from BT and drives all subsystems.
Runs on Core 0. Core 1 runs the ADS1262 read loop (see main.py).
"""
import struct
import time
from config import *
from ignition import Ignition
from comms import BTComms, build_packet, parse_packet
from calibration import load_calibration, apply_calibration, save_calibration
from leds import LEDs


class StateMachine:
    """Main state machine for test stand operation."""

    def __init__(self, bt: BTComms, ignition: Ignition, leds: LEDs):
        self.bt = bt
        self.ignition = ignition
        self.leds = leds

        self.state = STATE_IDLE
        self.continuity = CONT_UNKNOWN
        self.battery_mv = 4200  # Placeholder — no battery ADC implemented yet

        self.calibration = load_calibration()

        self.arm_time = None
        self.arm_window_s = DEFAULT_ARM_WINDOW_S
        self.fire_pulse_ms = DEFAULT_FIRE_PULSE_MS

        self.last_bt_activity = time.ticks_ms()

        # Rate-limit continuity checks to 10 Hz (every 100 ms)
        self._last_cont_check_ms = 0

    def update(self, adc_sample: int | None) -> None:
        """
        Main update loop. Called regularly from Core 0.

        Args:
            adc_sample: latest raw ADC count from Core 1 (or None if none available)
        """
        self.leds.update_status(self.state, self.continuity, self.battery_mv)

        # BT dropout watchdog
        now = time.ticks_ms()
        if self.bt.is_connected():
            self.last_bt_activity = now
        else:
            elapsed_s = time.ticks_diff(now, self.last_bt_activity) / 1000.0
            if elapsed_s > BT_DROPOUT_DISARM_S and self.state in (STATE_ARMED, STATE_FIRING):
                self._force_safe()
                self.state = STATE_IDLE

        # Continuity check at 10 Hz to avoid monopolising Core 0 ADC time
        if time.ticks_diff(now, self._last_cont_check_ms) >= 100:
            self.continuity = self.ignition.check_continuity()
            self._last_cont_check_ms = now

        # Process incoming BT command
        pkt = self.bt.recv_packet()
        if pkt:
            seq, pkt_type, payload = pkt
            accepted = self._handle_command(pkt_type, payload)
            ack_code = ACK_OK if accepted else ACK_REJECTED
            ack_payload = struct.pack('<HB', seq, ack_code)
            self.bt.send_packet(PKT_ACK, ack_payload)

        # State machine transitions
        if self.state == STATE_IDLE:
            pass

        elif self.state == STATE_ARMED:
            if self.arm_time is not None:
                elapsed_s = time.ticks_diff(now, self.arm_time) / 1000.0
                if elapsed_s > self.arm_window_s:
                    self._force_safe()
                    self.state = STATE_IDLE
                    self._send_status()

        elif self.state == STATE_FIRING:
            if not self.ignition.is_firing():
                self._force_safe()  # defensive: ensure gate LOW regardless of timer race
                self.state = STATE_COOLDOWN

        elif self.state == STATE_COOLDOWN:
            self.state = STATE_IDLE
            self._send_status()

        elif self.state == STATE_FAULT:
            pass

    def _handle_command(self, pkt_type: int, payload: bytes) -> bool:
        """
        Process a command packet.

        Returns:
            True if the command was accepted and acted on, False if rejected.
        """
        if pkt_type == CMD_ARM:
            if len(payload) >= 2 and self.state == STATE_IDLE and self.continuity == CONT_GOOD:
                self.arm_window_s = struct.unpack('<H', payload[0:2])[0]
                if self.arm_window_s == 0:
                    self.arm_window_s = DEFAULT_ARM_WINDOW_S
                self.state = STATE_ARMED
                self.arm_time = time.ticks_ms()
                self._send_status()
                return True
            return False

        elif pkt_type == CMD_FIRE:
            if len(payload) >= 2 and self.state == STATE_ARMED:
                pulse_ms = struct.unpack('<H', payload[0:2])[0]
                if pulse_ms == 0:
                    pulse_ms = DEFAULT_FIRE_PULSE_MS
                self.fire_pulse_ms = pulse_ms
                self.state = STATE_FIRING
                self.ignition.fire(pulse_ms)
                self._send_status()
                return True
            return False

        elif pkt_type == CMD_DISARM:
            if self.state in (STATE_ARMED, STATE_COOLDOWN):
                self._force_safe()
                self.state = STATE_IDLE
                self._send_status()
                return True
            return False

        elif pkt_type == CMD_TARE:
            # Tare requires ADS1262 access — deferred; accepted for future implementation
            return True

        elif pkt_type == CMD_SET_RATE:
            # Rate change requires cross-core synchronisation — deferred
            if len(payload) >= 1 and payload[0] in SPS_CODE_MAP:
                return True
            return False

        elif pkt_type == CMD_SET_CALIB:
            if len(payload) >= 8:
                offset = struct.unpack('<i', payload[0:4])[0]
                scale_x1e9 = struct.unpack('<i', payload[4:8])[0]
                self.calibration = {
                    'offset': offset,
                    'scale': scale_x1e9 / 1e9
                }
                save_calibration(self.calibration)
                return True
            return False

        elif pkt_type == CMD_GET_CALIB:
            offset = self.calibration['offset']
            scale_x1e9 = int(self.calibration['scale'] * 1e9)
            resp_payload = struct.pack('<ii', offset, scale_x1e9)
            self.bt.send_packet(PKT_CALIB_RESP, resp_payload)
            return True

        return False

    def _force_safe(self) -> None:
        """Pull gate LOW immediately. Does NOT change self.state — caller is responsible."""
        self.ignition.force_safe()

    def _send_status(self) -> None:
        """Send a PKT_STATUS heartbeat."""
        arm_remaining_s = 0
        if self.state == STATE_ARMED and self.arm_time is not None:
            now = time.ticks_ms()
            elapsed_s = time.ticks_diff(now, self.arm_time) / 1000.0
            arm_remaining_s = max(0, int(self.arm_window_s - elapsed_s))

        packet_loss_pct = 0  # Not tracking yet

        payload = struct.pack(
            '<BBHHB',
            self.state,
            self.continuity,
            self.battery_mv,
            arm_remaining_s,
            packet_loss_pct & 0xFF,
        )
        self.bt.send_packet(PKT_STATUS, payload)
