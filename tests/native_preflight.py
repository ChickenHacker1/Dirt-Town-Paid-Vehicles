"""Verify Paid Vehicles' native bindings against the supported Dirt Town executable."""
import argparse
import hashlib
from pathlib import Path
import re
import struct


ROOT = Path(__file__).resolve().parents[1]
BUILD = "25c710534b58"
SHA256 = "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35"
GAME = Path(r"E:\SteamLibrary\steamapps\common\Dirt Town\dirttown.exe")


class Image:
    def __init__(self, path):
        self.data = path.read_bytes()
        if hashlib.sha256(self.data).hexdigest() != SHA256:
            raise ValueError(f"Executable hash does not match Dirt Town {BUILD}")
        header, = struct.unpack_from("<I", self.data, 0x3C)
        _, count = struct.unpack_from("<HH", self.data, header + 4)
        size, = struct.unpack_from("<H", self.data, header + 20)
        optional = header + 24
        table = optional + size
        self.sections = [struct.unpack_from("<III", self.data, table + i * 40 + 12) for i in range(count)]
        unwind, size = struct.unpack_from("<II", self.data, optional + 112 + 3 * 8)
        self.functions = {a: b for a, b, _ in struct.iter_unpack("<III", self.read(unwind, size))}
        self.probes = 0

    def read(self, rva, size):
        for start, raw_size, offset in self.sections:
            if start <= rva and rva + size <= start + raw_size:
                offset += rva - start
                return self.data[offset:offset + size]
        raise ValueError(f"No bytes for RVA {rva:#x}")

    def match(self, rva, code):
        actual = self.read(rva, len(code))
        if actual != code:
            raise ValueError(f"At {rva:#x} expected {code.hex()}, found {actual.hex()}")
        self.probes += 1

    def call(self, rva, target, parent):
        self.match(rva, b"\xe8" + struct.pack("<i", target - rva - 5))
        if not parent <= rva < self.functions.get(parent, 0):
            raise ValueError(f"Call {rva:#x} is outside native caller {parent:#x}")


def validate(path):
    image = Image(path)
    source = "\n".join((ROOT / name).read_text(encoding="utf-8-sig") for name in (
        "native_build.hpp", "native_site.hpp", "pricing_editor.cpp", "mod.cpp", "station.cpp", "shop.cpp", "ownership.cpp",
        "vehicle_entry.cpp", "vehicle_cleanup.cpp", "native_machines.hpp", "framework/station_catalog.hpp", "register_runs.cpp",
        "new_save.cpp"))

    def value(name):
        if name.startswith("0x"):
            return int(name, 16)
        found = re.search(rf"\b{re.escape(name)}\s*=\s*(0x[0-9a-fA-F]+)\b", source)
        if not found:
            raise ValueError(f"Missing native constant {name}")
        return int(found[1], 16)

    hooks = {value(call): value(target) for call, target in
             re.findall(r"\bHookCall\(mod(?:_id)?, (\w+), (\w+),", source)}
    # Each UI hook must still be inside the retail Station or its native caller.
    # The save hooks and HUD are also called from other parts of the executable.
    callers = {
        0x9091DF: 0x909040, 0x9095B1: 0x909040, 0x9121F6: 0x909040, 0x91C1C5: 0x909040, 0x91D030: 0x909040,
        0x930614: 0x91F850,
        0x8EB689: 0x8EB650, 0x1296867: 0x1294410,
        0x128552A: 0x12846C0, 0x1285E1D: 0x12846C0,
        0xACA8CF: 0xACA770, 0xAAE0B2: 0xAACF50, 0x98C739: 0x98A8D0,
        0x12F33C2: 0x12F2980, 0x12F3532: 0x12F2980,
        0x12F398C: 0x12F2980, 0x12F3F8C: 0x12F2980, 0x12F57FD: 0x12F2980,
        0x12F5F37: 0x12F2980, 0x12F5FEA: 0x12F2980, 0x12F607C: 0x12F2980,
        0x12F6156: 0x12F2980, 0x12F7A44: 0x12F2980, 0x12FAAF6: 0x12F2980,
        0xF71224: 0xF5D1B0, 0x1090DCA: 0x10908B0, 0x10914A3: 0x1090FA0,
        0x11FC757: 0x11FC6A0, 0x11FC77B: 0x11FC6A0,
        0x907445: 0x9059A0, 0x9075CE: 0x9059A0, 0x9075DB: 0x9059A0,
        0x9071F0: 0x9059A0, 0x9074B0: 0x9059A0, 0x907587: 0x9059A0,
        0x1161A9C: 0x1160040,
        0x1160206: 0x1160040,
    }
    if callers.keys() != hooks.keys():
        raise ValueError("The audited call sites differ from the module's registrations")
    for address, function in hooks.items():
        image.call(address, function, callers[address])
    # Shared New Save Settings hooks also used by the Cash Control host.
    for address, function, caller in (
        (0x8EB689, 0x1294410, 0x8EB650),
        (0x1297E57, 0x127E210, 0x1294410),
        (0x129687F, 0x127E210, 0x1294410),
        (0x1296295, 0x12793C0, 0x1294410),
        (0x930614, 0x909040, 0x91F850),
    ):
        image.call(address, function, caller)
    image.call(0x1297E3F, 0x1280CF0, 0x1294410)  # Site Register list with its native path rows.
    image.call(0x1281D03, 0x183F930, 0x1280CF0)  # Site Register row names in both native layouts.
    image.call(0x12824D0, 0x183F930, 0x1280CF0)
    image.call(value("read_site_file_call_rva"), value("read_site_file_rva"), 0x91F850)
    image.match(0x1284788, bytes.fromhex("486380200100004869f8d0000000"))
    image.match(0x128541A, bytes.fromhex("4869dba80000004c01fb"))

    for name, signature in (
        ("catalog_rva", "prologue"), ("visible_rva", "visible_prologue"), ("image_rva", "image_prologue"),
        ("measure_rva", "measure_prologue"), ("station_slot_rva", "station_slot_prologue"),
        ("station_return_refusal_rva", "station_return_refusal_prologue"),
        ("find_rva", "find_prologue"), ("insert_rva", "insert_prologue"),
        ("append_rva", "append_prologue"), ("destroy_string_rva", "destroy_prologue"),
        ("read_site_file_call_rva", "read_site_file_call"), ("release_site_file_rva", "release_site_file_prologue"),
        ("delete_rva", "delete_prologue"),
        ("next_node_rva", "next_node_prologue"), ("previous_node_rva", "previous_node_prologue"),
        ("unlink_node_rva", "unlink_prologue"),
        ("editor_button_rva", "button_prologue"), ("push_editor_style_rva", "push_style_prologue"),
        ("pop_editor_style_rva", "pop_style_prologue"),
        ("driver_rva", "driver_prologue"), ("passenger_rva", "passenger_prologue"),
        ("spawn_vehicle_rva", "spawn_vehicle_prologue"), ("release_spawn_result_rva", "release_spawn_result_prologue"),
        ("excavator_tool_rva", "excavator_tool_prologue"), ("work_tool_rva", "work_tool_prologue"),
        ("fit_excavator_tool_rva", "fit_excavator_tool_prologue"),
        ("cycle_candidate_rva", "cycle_candidate_prologue"), ("timed_entry_rva", "timed_entry_prologue"),
        ("roster_tick_rva", "roster_tick_prologue"), ("walking_rva", "walking_prologue"),
        ("placed_model_rva", "placed_model_prologue"),
        ("player_actor_rva", "player_actor_prologue"), ("removal_head_rva", "removal_head_prologue"),
        ("removal_refusal_rva", "removal_refusal_prologue"), ("removal_group_rva", "removal_group_prologue"),
        ("occupied_rva", "occupied_prologue"), ("detach_from_tug_rva", "detach_from_tug_prologue"),
        ("excavator_rva", "excavator_prologue"), ("carrier_rva", "carrier_prologue"), ("pin_hitch_rva", "pin_hitch_prologue"),
        ("remove_vehicle_rva", "remove_vehicle_prologue"),
        ("saved_spawn_rva", "saved_spawn_prologue"), ("vehicle_player_rva", "vehicle_player_prologue"),
        ("release_vector_rva", "release_vector_prologue"),
    ):
        match = re.search(rf"\b{signature}\[\]\s*\{{([^}}]+)\}}", source)
        if not match:
            raise ValueError(f"Missing native signature {signature}")
        image.match(value(name), bytes(int(byte.strip(), 16) for byte in match[1].split(",")))
    # Native save restore spawns a separate tool and pins it to the exact vehicle.
    image.call(0x1099329, value("spawn_vehicle_rva"), 0x1092A30)
    image.call(0x1099360, value("excavator_tool_rva"), 0x1092A30)
    image.call(0x1099372, value("fit_excavator_tool_rva"), 0x1092A30)
    image.call(0x109BE65, value("work_tool_rva"), 0x1092A30)
    image.match(0x109BE57, b"\x48\x8b\x78" + bytes([value("fit_work_tool_virtual_offset")]))
    image.match(0x109BE7D, b"\x48\x8d\x93" + struct.pack("<I", value("physics_world_offset")))
    image.match(0x1056BA5, b"\x48\x83\xb8" + struct.pack("<I", value("excavator_payload_offset")) + b"\x00")
    image.match(0x10568DB, b"\x48\x8b\x40" + bytes([value("hitch_holder_virtual_offset")]))
    image.match(0xF3F26C, bytes.fromhex("c5fa1005cc8ddf00c53a59c0"))  # Loader spawn converts yaw from degrees.
    image.match(value("copy_size_rva"), bytes.fromhex("41b840040000"))  # 34 stock rows

    for name, rva, opcode in (
        ("online_offset", 0xE3060C, "80bb"),
        ("shop_open_offset", 0x12F55E0, "0fb680"),
        ("native_category_offset", 0x12F580A, "3887"),
        ("native_owned_offset", 0xCEABEF, "488d89"),
        ("money_offset", 0x12F3D56, "c5fb1088"),
        ("local_player_offset", 0x1066AC0, "8b91"),
        ("placed_attachment_choice_offset", 0xA1A78F, "488d97"),
        ("placed_attachment_model_offset", 0xF2F3C1, "498d8d"),
        ("loaded_strings_offset", 0x1098355, "498bb7"),
        ("collected_strings_offset", 0x108E739, "488b98"),
        ("filename_offset", 0x9F3C13, "488d8e"),  # Native editor's site filename.
        ("filename_offset", 0x108BC27, "4c8db6"),  # Same member in the gameplay save collector.
        ("world_machines_offset", 0xD49FC0, "488b91"),
        ("world_machines_end_offset", 0xD49FB6, "488b81"),
        ("world_model_data_offset", 0x108CFD0, "488b86"),
        ("world_model_data_end_offset", 0x1042049, "488bab"),
        ("world_model_data_offset", 0xA1A295, "488b83"),  # Selected-machine editor metadata.
        ("world_model_data_offset", 0xCF2436, "498b81"),  # Same array in the gameplay owner check.
        ("placed_owned_offset", 0xA1AA8F, "0fb687"),  # Stock Owned checkbox reads this flag.
        ("placed_owned_offset", 0xCF2441, "0fb680"),
        ("entry_ticks_offset", 0xD4A6EF, "8b91"),
        ("entry_target_offset", 0xD4A85C, "8b83"),
        ("controlled_machine_offset", 0xD4AFD7, "89b3"),
        ("control_mode_offset", 0xD4AFCD, "c783"),
        ("editor_mode_offset", 0x10450C4, "80b9"),
        ("read_only_world_offset", 0x10450CD, "80b9"),
        ("dispatch_pending_offset", 0x1066AD8, "4883bb"),
        ("dispatch_targets_offset", 0x1066AE2, "488b93"),
        ("dispatch_effect_offset", 0x1066B50, "80bb"),
        ("tow_parent_offset", 0x1046BC7, "488b9a"),
        ("excavator_payload_offset", 0xCF01B6, "488b80"),
        ("work_attachment_virtual_offset", 0xCB9D3B, "488b80"),
        ("hitch_eye_virtual_offset", 0x11982D6, "488b80"),
        ("carried_vehicle_virtual_offset", 0xCB8E24, "488b80"),
        ("hitchable_machines_offset", 0x11982A9, "488b99"),
        ("hitchable_machines_end_offset", 0x11982B0, "4c8bb1"),
        ("hitchable_machines_offset", 0x105CD5E, "4c8b9b"),
        ("hitchable_machines_end_offset", 0x105CD65, "4c8b8b"),
        ("tow_parent_offset", 0xF43B73, "488b8a"),  # The stock removal collector reads the registered receiver.
        ("tow_parent_offset", 0xD47B8A, "448b80"),  # The excavator treats these bytes as set-down state.
    ):
        image.match(rva, bytes.fromhex(opcode) + struct.pack("<I", value(name)))
    for rva, code in (
        (0xCF1979, "480550010000"),  # Native model key for an item on the hitch registry.
        (0xD5502B, "4c8b4a08"), (0xD55073, "488b7e28"), (0xD55085, "488b6e20"),
        (0x12F5802, "488bbc2420090000"), (0x12F3991, "85c04c0f44e6"),
        (0x12F51D6, "41b9e8641eff"),  # Selected dispatch tab's orange underline.
        (0x91C1CA, "83f8010f8451090000"),  # Return 1 to close the Station normally.
        (0x12F4A29, "41b9cdb680ff"), (0x12F52A1, "41b9e8641eff"),  # Boxed Shop faces.
        (0x12F5947, "41b916a08aff"), (0x12F5B16, "bb16a08aff"),  # Selected card outline and title.
        (0x12F59D7, "41b90000002d"), (0x12F5A51, "41b9ffffffff"),  # Card shadow and white face.
        (0x12F5A92, "41b916a08a1e"), (0x12F5AB8, "c744243030000000"),  # Card tint and photo corners.
        (0x17CADD7, "488b8020160000c6800b01000001488b8020030000"),
        (0xACA8B4, "488b8c24f00700004d89f84889da"),  # Inner toolbar keeps the native Site argument.
        (0xAAE0B7, "c744242800000000440fb6c6"),  # Stock row continues with another action.
        (0x98C73E, "84c00f85a20300008b842420050000"),  # Terrain switches on the post-hook event type.
        (0x9091C1, "4c89e14c8b842488020500488b942470020500"),  # Site is the first argument to the load call.
        (0xF6B678, "80bc2463020000000f85755b0000"),  # Native load branches to save apply only on resume.
        (0x11FC750, "486350044c89c9"), (0x11FC770, "48635004448b40084c89c9"),  # Local action arguments.
        (0xD4AFCD, "c783f05401000200000089b3ec540100"),  # Driver selects a controlled machine.
        (0xD4BA75, "89b084110000899080110000"),  # Passenger seat and target writes.
        (0xD4A714, "48b800000000ffffffff48898330580100"),  # Timer and index cancel together.
        (0x108CFD7, "488d4f20488b14d8"), (0x10939C4, "4c8d7520"),  # Model ID through save and registry.
        (0xEFCCF9, "498b4424084885c0744d4883f805"),  # Native site uses the same leading string for stock class.
        (0xCB9FE7, "83b9f054010002"), (0xCBA0C9, "8b8080110000c1e81f"),  # On foot, including passenger exit.
        (0x105F0B0, "48c70100000000"),  # Removal clears stable roster slots.
        (0xD55073, "488b7e28"), (0xD550A8, "8b4640"), (0xD550C5, "0fb74644"),  # Order option and flags.
        (0xD54875, "4883bc24d8000000000f8416010000"), (0xD5499A, "bdffffffff"),  # Empty option skips fitting.
        (0xCF01DA, "488b40" + f'{value("hitch_holder_virtual_offset"):02x}'),  # Native tow queries the live hitch holder.
        (0x1ACE750, "488d81f00f0000c3"), (0x1C09FD0, "488d8110f0ffffc3"),  # Eye and machine are distinct pointers.
        (0x105D472, "4c8b82" + struct.pack("<I", value("tow_parent_offset")).hex()),  # Removal checks the incoming parent.
        (0x526C09, "48c780" + struct.pack("<I", value("tow_parent_offset")).hex() + "00000000"),  # Unlink clears the tail.
        (0x1160201, "31d24c89f1"),  # Main simulation calls the native departure pass with the live Site.
        (0xDE7514, "498b0cd14885c97413"), (0xDF4DCE, "83f8ff0f84b90d0000"),  # Stock chains handle a missing machine slot.
        (0x1262601, "488d0d6af3ae00"), (0x12F2B4B, "488d0dc475a600"),
    ):
        image.match(rva, bytes.fromhex(code))
    image.match(0x1D5B880, struct.pack("<4f", 42 / 255, 35 / 255, 24 / 255, 1.0))
    image.match(0x1D5B890, struct.pack("<4f", 179 / 255, 58 / 255, 43 / 255, 1.0))
    image.match(0x1D51972, b"esc card\0")
    image.match(0x1D5A116, b"station board\0")
    image.call(0xCEAC01, value("find_rva"), 0xCEABE0)
    image.call(0xCF2C81, value("insert_rva"), 0xCF2B70)
    image.call(0x12F5F4B, value("measure_rva"), 0x12F2980)
    image.call(0x12F5AF1, value("image_rva"), 0x12F2980)
    image.call(0x91CB2C, 0x8E82B0, 0x909040)
    image.call(0x917BAA, 0xB0F850, 0x909040)  # Native profile saves credits and class records together.
    image.call(0x918C78, 0xB0F850, 0x909040)  # Site exit uses the same serializer.
    image.call(0xABA7B3, 0xA1A1F0, 0xAB9F90)  # Selected-machine info in the native selection panel.
    image.call(0xA1AAB4, 0x18709A0, 0xA1A1F0)  # The native checkbox applies undoable placement edits.
    image.call(0xF2F3B4, 0x6C09A0, 0xF2EC30)  # Resolve the editor's fitted attachment before writing its catalog ID.
    image.call(0x108EAF7, value("destroy_string_rva"), hooks[0x1090DCA])
    image.call(0x108EB35, value("delete_rva"), hooks[0x1090DCA])
    image.call(0x108CFDF, 0x1BCAB70, hooks[0x1090DCA])  # Copy the placed model's string into the save model slot.
    image.call(0x108CFC7, value("saved_spawn_rva"), hooks[0x1090DCA])  # The collector writes the model key for a spawned slot.
    image.call(0x10939DB, 0x40CC30, hooks[0xF71224])  # Restore resolves that model slot by registry ID.
    image.call(0xCECDF9, value("removal_refusal_rva"), value("roster_tick_rva"))
    image.call(0x105030B, value("removal_group_rva"), value("removal_refusal_rva"))
    image.call(0x1050276, value("occupied_rva"), value("removal_refusal_rva"))
    image.call(0x105D596, value("detach_from_tug_rva"), 0x105C580)
    image.call(0x1046BD7, value("carrier_rva"), value("detach_from_tug_rva"))
    image.call(0x1046C76, value("excavator_rva"), value("detach_from_tug_rva"))
    image.call(0x1046C93, value("pin_hitch_rva"), value("detach_from_tug_rva"))
    image.call(0xCF01AC, 0xCA61D0, 0xCF0170)
    image.call(0xD47B85, 0xCA61D0, 0xD47B40)
    image.match(0x1D292B0, b"%s: tiltrotator set-down let go after %d ticks at tick %d\0")
    image.call(0x11671F7, 0xDF2800, 0x1160040)  # Native chain update runs after the removal hook.
    image.call(0xDF4DC3, 0xDE74F0, 0xDF2800)
    image.call(0xDF5BED, 0xDE8140, 0xDF2800)
    image.call(0x105C639, value("removal_group_rva"), 0x105C580)
    image.call(0x105FA22, value("player_actor_rva"), value("remove_vehicle_rva"))
    image.call(0x105FA6E, value("removal_head_rva"), value("remove_vehicle_rva"))
    image.call(0x105FBA2, 0x1050DF0, value("remove_vehicle_rva"))  # Native seating/target cleanup.
    image.call(0x105FBAD, 0x105C580, value("remove_vehicle_rva"))
    image.call(0x1066AD1, value("station_slot_rva"), 0x1066AB0)
    image.call(0x1066B87, value("station_return_refusal_rva"), 0x1066AB0)
    image.call(0x1050D51, value("vehicle_player_rva"), value("station_return_refusal_rva"))
    image.call(0x105F078, 0x1059F90, 0x105C580)  # Return machine to its native class pool.
    jump_table = 0x1D4A714
    for action, target in ((1, 0x11FC6DB), (8, 0x11FC750), (9, 0x11FC770)):
        image.match(jump_table + 4 * action, struct.pack("<i", target - jump_table))
    for call, callee, parent in ((0x109C03F, 0xD49FB0, hooks[0xF71224]), (0x906A15, 0xD4BBB0, 0x9059A0),
                                  (0xF5401D, 0xD4B900, 0xF51800), (0xF5410E, 0xD49FB0, 0xF51800)):
        if call in hooks:
            raise ValueError(f"Vehicle entry hook overlaps a native restore, exit, or scripted action at {call:#x}")
        image.call(call, callee, parent)
    # These adjacent editor hooks are owned by Land Ownership or the game.
    # Paid Vehicles leaves them available in either plugin load order.
    for call, callee, parent in ((0x98D25D, 0xACA770, 0x98A8D0), (0xAAE08E, 0xA9A750, 0xAACF50),
                                  (0x98C4E1, 0x1889F40, 0x98A8D0)):
        if call in hooks:
            raise ValueError(f"Editor hook overlaps peer mod at {call:#x}")
        image.call(call, callee, parent)

    manifest = (ROOT / "package/paid_vehicles/mod.toml").read_text(encoding="utf-8")
    if f'game = ["{BUILD}"]' not in manifest or f'game_id[] = "{BUILD}"' not in source:
        raise ValueError("Manifest and runtime must target the audited build")
    if '"pricing tuning"' in manifest or "Alt+Shift+V" in source:
        raise ValueError("Gameplay pricing editor shortcut is still present")
    print(f"Verified {len(hooks)} hook call sites and {image.probes} binary probes for Dirt Town {BUILD}.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", nargs="?", type=Path, default=GAME)
    try:
        validate(parser.parse_args().exe)
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"Native preflight failed: {error}\n")
