"""Read-only probe for the six-field RF packed render-state descriptor."""

import hashlib, json, os, traceback
import ida_auto, ida_bytes, ida_funcs, ida_hexrays, ida_idaapi, ida_idp, ida_lines, ida_loader, ida_nalt, idautils, idc

EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
TARGETS = {
    "pack": 0x00416EE0,
    "get_texture_mode": 0x005C5920,
    "get_rgb_selector": 0x005DF6C0,
    "get_alpha_selector": 0x005DF6E0,
    "get_blend_selector": 0x005DF700,
    "get_depth_selector": 0x005DF720,
    "get_fog_selector": 0x005DF740,
    "set_depth_selector": 0x005DF760,
}

def sha256_file(path):
    d=hashlib.sha256()
    with open(path,"rb") as f:
        for b in iter(lambda:f.read(1024*1024),b""): d.update(b)
    return d.hexdigest()

def patched_addresses():
    out=[]
    def visit(ea,_p,_o,_n): out.append("0x%08X"%ea); return 0
    ida_bytes.visit_patched_bytes(0,ida_idaapi.BADADDR,visit)
    return out

def insn(ea):
    size=ida_bytes.get_item_size(ea)
    return {"address":"0x%08X"%ea,"bytes":(ida_bytes.get_bytes(ea,size) or b"").hex(),
            "text":ida_lines.tag_remove(idc.generate_disasm_line(ea,0) or ""),
            "repeatable_comment":idc.get_cmt(ea,True) or ""}

def record(label,ea):
    f=ida_funcs.get_func(ea)
    if not f or f.start_ea!=ea: raise RuntimeError("missing function 0x%08X"%ea)
    body=ida_bytes.get_bytes(ea,f.end_ea-ea) or b""
    try: pseudo=str(ida_hexrays.decompile(ea)); error=""
    except Exception as exc: pseudo=""; error=repr(exc)
    callers=[]
    for site in idautils.CodeRefsTo(ea,False):
        caller=ida_funcs.get_func(site)
        callers.append({"site":"0x%08X"%site,"function":"0x%08X"%caller.start_ea if caller else "",
                        "name":ida_funcs.get_func_name(caller.start_ea) if caller else ""})
    return {"label":label,"start":"0x%08X"%ea,"end":"0x%08X"%f.end_ea,
            "name":ida_funcs.get_func_name(ea),"type":idc.get_type(ea) or "",
            "body_sha256":hashlib.sha256(body).hexdigest(),
            "repeatable_comment":ida_funcs.get_func_cmt(f,True) or "","pseudocode":pseudo,
            "decompile_error":error,"callers":callers,
            "disassembly":[insn(i) for i in idautils.FuncItems(ea)]}

def main():
    output=os.path.abspath(idc.ARGV[1]); os.makedirs(os.path.dirname(output),exist_ok=True)
    ida_loader.set_database_flag(ida_loader.DBFL_TEMP,True); ida_auto.auto_wait(); ida_hexrays.init_hexrays_plugin()
    input_sha=sha256_file(ida_nalt.get_input_file_path())
    if input_sha!=EXPECTED_EXE_SHA256: raise RuntimeError("RF.exe hash mismatch")
    report={"probe_kind":"read_only_packed_render_state_layout","database":idc.get_idb_path(),
            "input_sha256":input_sha,"patched_bytes":patched_addresses(),
            "targets":{label:record(label,ea) for label,ea in TARGETS.items()}}
    with open(output,"w",encoding="utf-8") as f: json.dump(report,f,indent=2,sort_keys=True); f.write("\n")
    print("UNREALRED_PACKED_RENDER_STATE_PROBE targets=%d patches=%d"%(len(TARGETS),len(report["patched_bytes"])))

try: main(); idc.qexit(0)
except Exception: traceback.print_exc(); ida_idp.process_config_directive("ABANDON_DATABASE=YES"); idc.qexit(1)
