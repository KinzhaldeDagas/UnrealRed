"""Clean-reopen verifier for RF material type-0 fixed-state annotations."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_idaapi
import ida_idp
import ida_nalt
import idc


EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [material-type0-fixed-state-20260903]"
FUNCTIONS = {
    0x005D09C0: (0x005D2AFA, "rf_renderer_apply_packed_render_state", "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2"),
    0x005D78B0: (0x005D8CAB, "rf_d3d8_submit_mesh_faces", "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba"),
}
INSTRUCTIONS = {
    0x005D2704:"837dd405",0x005D276C:"6a00",0x005D2786:"833d1ccd870100",0x005D278F:"c745d001000000",0x005D2798:"8b0d1ccd8701",0x005D27A8:"83c102",0x005D27B2:"6a07",0x005D27CA:"6a00",0x005D27CC:"6a0e",
    0x005D28FE:"6a00",0x005D2918:"833d1ccd870100",0x005D2921:"c745c801000000",0x005D292A:"8b151ccd8701",0x005D293A:"83c202",0x005D2944:"6a07",0x005D295C:"6a01",0x005D295E:"6a0e",
    0x005D29A4:"833d1ccd870100",0x005D29AD:"c745c401000000",0x005D29B6:"8b151ccd8701",0x005D29C6:"83c202",0x005D29D0:"6a07",0x005D29E8:"6a01",0x005D29EA:"6a0e",0x005D2A2B:"6a01",0x005D2A2D:"6a0f",0x005D2A46:"6a10",0x005D2A48:"6a18",0x005D2A60:"6a07",0x005D2A62:"6a19",
    0x005D8346:"83e108",0x005D8349:"7424",0x005D8353:"8b1554cc8701",0x005D8362:"e81964faff",0x005D8375:"0fb65108",0x005D837B:"7420",0x005D8385:"a160cc8701",0x005D8393:"e8e863faff",0x005D83A4:"e8d7e1f9ff",0x005D83B1:"7421",0x005D83B3:"6a00",0x005D83B5:"6a05",0x005D83B7:"6a03",0x005D83B9:"6a03",0x005D83BB:"6a02",0x005D83BD:"6a01",0x005D83C5:"e816ebe3ff",0x005D83D4:"8b158ccc8701",0x005D83F7:"e88463faff",
    0x0062DFC5:"6a01",0x0062DFC7:"6a02",0x0062DFD4:"e8078fdeff",0x0062E025:"6a04",0x0062E027:"6a03",0x0062E034:"e8a78edeff",0x0062E085:"6a01",0x0062E087:"6a03",0x0062E094:"e8478edeff",
}


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def patched_addresses():
    result = []
    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, lambda ea, _fp, _ov, _pv: result.append("0x%08X" % ea) or 0)
    return result


def main():
    report_path = os.path.abspath(idc.ARGV[1])
    ida_auto.auto_wait()
    failures = []
    input_sha = sha256_file(ida_nalt.get_input_file_path())
    if input_sha != EXPECTED_EXE_SHA256:
        failures.append("RF.exe hash mismatch")
    functions = []
    for ea, (end, name, expected_hash) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        actual_hash = ""
        if function:
            actual_hash = hashlib.sha256(ida_bytes.get_bytes(function.start_ea, function.end_ea-function.start_ea) or b"").hexdigest()
        marker_ok = bool(function and MARKER in (ida_funcs.get_func_cmt(function, True) or ""))
        ok = bool(function and function.start_ea == ea and function.end_ea == end and ida_funcs.get_func_name(ea) == name and actual_hash == expected_hash and marker_ok)
        if not ok:
            failures.append("Function verification failed at 0x%08X" % ea)
        functions.append({"address":"0x%08X"%ea,"verified":ok,"body_sha256":actual_hash,"marker_ok":marker_ok})
    instructions = []
    for ea, expected_bytes in sorted(INSTRUCTIONS.items()):
        actual = ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b""
        marker_ok = MARKER in (ida_bytes.get_cmt(ea, True) or "")
        ok = actual.hex() == expected_bytes and marker_ok
        if not ok:
            failures.append("Instruction verification failed at 0x%08X" % ea)
        instructions.append({"address":"0x%08X"%ea,"bytes":actual.hex(),"verified":ok,"marker_ok":marker_ok})
    patched = patched_addresses()
    if patched:
        failures.append("RF.i64 contains patched bytes")
    report = {"clean_reopen_verified":not failures,"database":idc.get_idb_path(),"input_sha256":input_sha,"failure_count":len(failures),"failures":failures,"functions":functions,"instructions":instructions,"patched_bytes":patched}
    with open(report_path,"w",encoding="utf-8") as destination:
        json.dump(report,destination,indent=2,sort_keys=True); destination.write("\n")
    if failures:
        raise RuntimeError("Material type-0 fixed-state verification failed")


try:
    main(); ida_idp.process_config_directive("ABANDON_DATABASE=YES"); idc.qexit(0)
except Exception:
    traceback.print_exc(); ida_idp.process_config_directive("ABANDON_DATABASE=YES"); idc.qexit(1)
