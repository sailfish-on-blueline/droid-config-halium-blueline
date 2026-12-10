from pathlib import Path
import runpy
import unittest
from unittest.mock import Mock, call, patch


SIM = runpy.run_path(str(Path(__file__).resolve().parents[1] / "sparse/usr/bin/blueline-sim"))


class SimSelectionTests(unittest.TestCase):
    def test_startup_records_existing_slot_without_saved_selection(self):
        radio = Mock()
        radio.wait_for_slots.return_value = [(1, 0, 0), (1, 1, 0)]

        self.assertEqual(SIM["apply_slot"](radio, None), "physical")
        radio.map_slot.assert_not_called()

    @patch("time.sleep")
    def test_startup_slot_status_error_retries_before_mapping(self, sleep):
        radio = Mock()
        radio.slots.side_effect = [
            SIM["RadioNotReady"]("radio error 38"),
            [(1, 1, 0), (1, 0, 0)],
        ]
        radio.wait_for_slots.side_effect = lambda: SIM["RadioConfig"].wait_for_slots(radio)

        SIM["apply_slot"](radio, "physical")

        self.assertEqual(radio.slots.call_count, 2)
        sleep.assert_called_once_with(0.5)
        radio.map_slot.assert_called_once_with(1)

    @patch("time.monotonic", side_effect=[0, 20])
    def test_exhausted_startup_wait_skips_mapping(self, _monotonic):
        radio = Mock()
        radio.slots.side_effect = SIM["RadioNotReady"]("radio error 38")
        radio.wait_for_slots.side_effect = lambda: SIM["RadioConfig"].wait_for_slots(radio)

        with self.assertRaises(SIM["RadioNotReady"]):
            SIM["apply_slot"](radio, "physical")

        radio.map_slot.assert_not_called()

    @patch("time.sleep")
    def test_live_switch_waits_for_a_different_card_before_saving(self, _sleep):
        switch = SIM["switch_slot"]
        send = Mock()
        save = Mock()
        read = Mock(side_effect=["old-card", "", "old-card", "new-card"])

        with patch.dict(switch.__globals__, send_slot_mapping=send, write_slot=save):
            switch("esim", "physical", "physical", read)

        send.assert_called_once_with("esim")
        self.assertEqual(read.call_count, 4)
        self.assertEqual(save.call_args_list, [
            call(SIM["SELECTION"], "esim"),
            call(SIM["ACTIVE_SLOT"], "esim"),
        ])

    def test_failed_live_switch_restores_the_previous_slot_and_preference(self):
        switch = SIM["switch_slot"]
        send = Mock()
        save = Mock()
        confirm = Mock(side_effect=[RuntimeError("No new card"), None])

        with patch.dict(
            switch.__globals__, send_slot_mapping=send, write_slot=save, wait_for_card=confirm
        ):
            with self.assertRaisesRegex(RuntimeError, "No new card"):
                switch("esim", "physical", "physical", Mock(return_value="old-card"))

        self.assertEqual(send.call_args_list, [call("esim"), call("physical")])
        save.assert_called_once_with(SIM["SELECTION"], "physical")
