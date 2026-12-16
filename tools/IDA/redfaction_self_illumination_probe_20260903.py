"""Read-only probe for RF mesh material self-illumination and fade helpers."""

import hashlib, json, os, re, traceback
import ida_auto, ida_bytes, ida_funcs, ida_hexrays, ida_idaapi, ida_idp, ida_lines, ida_loader, ida_nalt, idautils, idc

EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
TARGETS = {
    "mesh_material_source_loader_a": 0x005B82C0,
    "mesh_material_source_loader_b": 0x005BDFF0,
    "runtime_material_initialize": 0x005C9340,
    "runtime_material_copy": 0x005C9850,
    "float_to_byte_saturate": 0x00567830,
    "material_texture_frame": 0x005C90F0,
    "material_transition_term": 0x005C9580,
    "material_self_illumination_term": 0x005C9690,
    "material_mesh_fade_term": 0x005C9770,
    "mesh_face_consumer": 0x005D78B0,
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
            "repeatable_comment":idc.get_cmt(ea,True) or "","comment":idc.get_cmt(ea,False) or ""}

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
    callees=[]; seen=set()
    for site in idautils.FuncItems(ea):
        for target in idautils.CodeRefsFrom(site,False):
            callee=ida_funcs.get_func(target)
            if not callee or callee.start_ea==ea or (site,callee.start_ea) in seen: continue
            seen.add((site,callee.start_ea))
            callees.append({"site":"0x%08X"%site,"function":"0x%08X"%callee.start_ea,
                            "name":ida_funcs.get_func_name(callee.start_ea)})
    return {"label":label,"start":"0x%08X"%ea,"end":"0x%08X"%f.end_ea,
            "name":ida_funcs.get_func_name(ea),"type":idc.get_type(ea) or "",
            "body_sha256":hashlib.sha256(body).hexdigest(),
            "repeatable_comment":ida_funcs.get_func_cmt(f,True) or "", "pseudocode":pseudo,
            "decompile_error":error,"callers":callers,"callees":callees,
            "disassembly":[insn(i) for i in idautils.FuncItems(ea)]}

def main():
    output=os.path.abspath(idc.ARGV[1]); os.makedirs(os.path.dirname(output),exist_ok=True)
    ida_loader.set_database_flag(ida_loader.DBFL_TEMP,True); ida_auto.auto_wait(); ida_hexrays.init_hexrays_plugin()
    input_sha=sha256_file(ida_nalt.get_input_file_path())
    if input_sha!=EXPECTED_EXE_SHA256: raise RuntimeError("RF.exe hash mismatch")
    report={"probe_kind":"read_only_self_illumination_decode","database":idc.get_idb_path(),
            "input_sha256":input_sha,"patched_bytes":patched_addresses(),
            "targets":{label:record(label,ea) for label,ea in TARGETS.items()},
            "material_curve_field_hits":[]}
    field_pattern=re.compile(r"\+(?:0?78h|0?B8h|0?BCh)\]")
    for function_ea in idautils.Functions(0x005B0000,0x005E0000):
        function=ida_funcs.get_func(function_ea)
        for ea in idautils.FuncItems(function_ea):
            text=ida_lines.tag_remove(idc.generate_disasm_line(ea,0) or "")
            if field_pattern.search(text):
                report["material_curve_field_hits"].append({"address":"0x%08X"%ea,
                    "function":"0x%08X"%function_ea,"function_name":ida_funcs.get_func_name(function_ea),
                    "text":text,"bytes":(ida_bytes.get_bytes(ea,ida_bytes.get_item_size(ea)) or b"").hex()})
    with open(output,"w",encoding="utf-8") as f: json.dump(report,f,indent=2,sort_keys=True); f.write("\n")
    print("UNREALRED_SELF_ILLUMINATION_PROBE targets=%d patches=%d"%(len(TARGETS),len(report["patched_bytes"])))

try: main(); idc.qexit(0)
except Exception: traceback.print_exc(); ida_idp.process_config_directive("ABANDON_DATABASE=YES"); idc.qexit(1)
