"""
Top-level state machine. Processes commands from BT and drives all subsystems.
Runs on Core 0. Core 1 runs the ADS1262 read loop (see main.py).
"""
import struct
import time
from config import *
from ignition import Ignition
from comms import BTComms, build_packet, parse_packet
from calibration import load_calibration, apply_calibration
from leds import LEDs
from watchdog import feed_watchdog


class StateMachine:
    """Main state machine for test stand operation."""

    def __init__(self, bt: BTComms, ignition: Ignition, leds: LEDs):
        """
        Initialize state machine.

        Args:
            bt: BTComms instance
            ignition: Ignition instance
            leds: LEDs instance
        """
        self.bt = bt
        self.ignition = ignition
        self.leds = leds

        self.state = STATE_IDLE
        self.continuity = CONT_UNKNOWN
        self.battery_mv = 4200  # Dummy value for now

        # Calibration data
        self.calibration = load_calibration()

        # Arm window timeout
        self.arm_time = None
        self.arm_window_s = DEFAULT_ARM_WINDOW_S

        # Fire pulse time
        self.fire_pulse_ms = DEFAULT_FIRE_PULSE_MS

        # Last BT activity timestamp
        self.last_bt_activity = time.ticks_ms()

    def update(self, adc_sample: int | None) -> None:
        """
        Main update loop. Called regularly from Core 0.

        Args:
            adc_sample: latest raw ADC count from Core 1 (or None if none available)
        """
        # Feed hardware watchdog
        feed_watchdog()

        # Update LED/buzzer display
        self.leds.update_status(self.state, self.continuity, self.battery_mv)

        # Check BT dropout
        now = time.ticks_ms()
        if self.bt.is_connected():
            self.last_bt_activity = now
        else:
            elapsed_s = time.ticks_diff(now, self.last_bt_activity) / 1000.0
            if elapsed_s > BT_DROPOUT_DISARM_S and self.state == STATE_ARMED:
                self._force_safe()
                self.state = STATE_IDLE

        # Check continuity
        self.continuity = self.ignition.check_continuity()

        # Process BT commands
        pkt = self.bt.recv_packet()
        if pkt:
            seq, pkt_type, payload = pkt
            self._handle_command(pkt_type, payload)
            # Send ACK
            ack_payload = struct.pack('<HB', seq, ACK_OK)
            self.bt.send_packet(PKT_ACK, ack_payload)

        # State machine logic
        if self.state == STATE_IDLE:
            pass  # Waiting for ARM command

        elif self.state == STATE_ARMED:
            # Check auto-disarm timeout
            if self.arm_time is not None:
                elapsed_s = time.ticks_diff(now, self.arm_time) / 1000.0
                if elapsed_s > self.arm_window_s:
                    self.state = STATE_IDLE
                    self._send_status()

        elif self.state == STATE_FIRING:
            # Check if fire pulse is complete
            if not self.ignition.is_firing():
                self.state = STATE_COOLDOWN

        elif self.state == STATE_COOLDOWN:
            # Cooldown complete immediately; return to idle
            self.state = STATE_IDLE
            self._send_status()

        elif self.state == STATE_FAULT:
            # Fault state; wait for disarm command
            pass

    def _handle_command(self, pkt_type: int, payload: bytes) -> None:
        """Process a command packet."""
        if pkt_type == CMD_ARM:
            if len(payload) >= 2 and self.state == STATE_IDLE and self.continuity == CONT_GOOD:
                self.arm_window_s = struct.unpack('<H', payload[0:2])[0]
                if self.arm_window_s == 0:
                    self.arm_window_s = DEFAULT_ARM_WINDOW_S
                self.state = STATE_ARMED
                self.arm_time = time.ticks_ms()
                self._send_status()

        elif pkt_type == CMD_FIRE:
            if len(payload) >= 2 and self.state == STATE_ARMED:
                pulse_ms = struct.unpack('<H', payload[0:2])[0]
                if pulse_ms == 0:
                    pulse_ms = DEFAULT_FIRE_PULSE_MS
                self.fire_pulse_ms = pulse_ms
                self.state = STATE_FIRING
                self.ignition.fire(pulse_ms)
                self._send_status()

        elif pkt_type == CMD_DISARM:
            if self.state in (STATE_ARMED, STATE_COOLDOWN):
                self._force_safe()
                self.state = STATE_IDLE
                self._send_status()

        elif pkt_type == CMD_TARE:
            # Tare not implemented yet in this version
            pass

        elif pkt_type == CMD_SET_RATE:
            if len(payload) >= 1:
                sps_code = payload[0]
                if sps_code in SPS_CODE_MAP:
                    # Rate change deferred to main.py ADS1262 setup
                    pass

        elif pkt_type == CMD_SET_CALIB:
            if len(payload) >= 8:
                offset = struct.unpack('<i', payload[0:4])[0]
                scale_x1e9 = struct.unpack('<i', payload[4:8])[0]
                self.calibration = {
                    'offset': offset,
                    'scale': scale_x1e9 / 1e9
                }
                # Save to flash
                from calibration import save_calibration
                save_calibration(self.calibration)

        elif pkt_type == CMD_GET_CALIB:
            # Send calibration response
            offset = self.calibration['offset']
            scale_x1e9 = int(self.calibration['scale'] * 1e9)
            payload = struct.pack('<ii', offset, scale_x1e9)
            self.bt.send_packet(PKT_CALIB_RESP, payload)

    def _force_safe(self) -> None:
        """Emergency safe: stop fire, go to safe state."""
        self.ignition.force_safe()
        self.state = STATE_IDLE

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
