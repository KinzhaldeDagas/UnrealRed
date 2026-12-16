"""Persist the verified six-field packed render-state layout into RF.i64."""

import hashlib, json, os, traceback
import ida_auto, ida_bytes, ida_funcs, ida_idaapi, ida_idp, ida_loader, ida_name, ida_nalt, idc

EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [packed-render-state-layout-20260903]"
PRIOR_PACK_COMMENT = "VERIFIED [impact-glass-render]: Packs six immediate-mode render-state fields into one 32-bit RF renderer descriptor."

FUNCTIONS = {
    0x00416EE0: {"name":"rf_render_state_pack","end":0x00416F1E,"body_sha256":"8c4c722ce3fea2c3405e0973ac1941016d55f06efc8fa4a1c049c148b0878e13","before_names":("rf_render_state_pack",),"before_comments":(PRIOR_PACK_COMMENT,),"comment":PRIOR_PACK_COMMENT+"\n"+MARKER+": Exact layout: texture mode bits 0..4, RGB-modulation selector 5..9, alpha-modulation selector 10..14, blend selector 15..19, depth/alpha-test selector 20..24, and fog selector 25..29. The packer shifts and ORs inputs without masking; bits 30..31 are unused for valid 0..31 inputs."},
    0x005C5920: {"name":"rf_render_state_get_texture_mode","end":0x005C5933,"body_sha256":"9bdb6b3e17bcd7ac8ea92d91379f765ee7b4d9b6fc685634cb97ff0ced4ca298","before_names":("sub_5C5920",),"before_comments":("",),"comment":MARKER+": Extracts texture mode as descriptor bits 0..4."},
    0x005DF6C0: {"name":"rf_render_state_get_rgb_modulation_selector","end":0x005DF6D6,"body_sha256":"e1e9fc7536308484aef7dfec1db0e43162af9e73fd7c964ce91b8d58582b97a6","before_names":("sub_5DF6C0",),"before_comments":("",),"comment":MARKER+": Extracts the RGB-modulation selector as descriptor bits 5..9."},
    0x005DF6E0: {"name":"rf_render_state_get_alpha_modulation_selector","end":0x005DF6F6,"body_sha256":"b9ceaa023ba81fb8b22be7889f03b5d93e7b44a96d4873a8afbb3401ea8f42fd","before_names":("sub_5DF6E0",),"before_comments":("",),"comment":MARKER+": Extracts the alpha-modulation selector as descriptor bits 10..14."},
    0x005DF700: {"name":"rf_render_state_get_blend_selector","end":0x005DF716,"body_sha256":"d65fb304d8e1778c16a8dbc630e6e84927ba28a2378069ae791e2581eba28793","before_names":("sub_5DF700",),"before_comments":("",),"comment":MARKER+": Extracts the D3D8 alpha-blend selector as descriptor bits 15..19."},
    0x005DF720: {"name":"rf_render_state_get_depth_alpha_test_selector","end":0x005DF736,"body_sha256":"f7c8605ba79030fd5d30a517a5788879711f05c88851316bdd6f193c6351748e","before_names":("sub_5DF720",),"before_comments":("",),"comment":MARKER+": Extracts the combined depth/alpha-test selector as descriptor bits 20..24."},
    0x005DF740: {"name":"rf_render_state_get_fog_selector","end":0x005DF756,"body_sha256":"4c6cf71c80a73f9f03e0d3ca79b20b91d141f386259998692d57698ebf50914f","before_names":("sub_5DF740",),"before_comments":("",),"comment":MARKER+": Extracts the fog selector as descriptor bits 25..29."},
    0x005DF760: {"name":"rf_render_state_set_texture_mode","end":0x005DF787,"body_sha256":"1da036b8e2581441263660879f8f59b2e52d4b2fcdcba59e9316ffa4caa3b249","before_names":("sub_5DF760",),"before_comments":("",),"comment":MARKER+": Replaces descriptor bits 0..4 by clearing the low five bits and ORing the supplied value. The value is not masked; verified callers supply valid texture modes, including the mode-4 compatibility rewrite to mode 5."},
}

INSTRUCTIONS = {
    0x00416EEA:("c1e005",MARKER+": Shifts the RGB-modulation selector into bits 5..9."),
    0x00416EF3:("c1e10a",MARKER+": Shifts the alpha-modulation selector into bits 10..14."),
    0x00416EFB:("c1e20f",MARKER+": Shifts the blend selector into bits 15..19."),
    0x00416F03:("c1e114",MARKER+": Shifts the depth/alpha-test selector into bits 20..24."),
    0x00416F0B:("c1e219",MARKER+": Shifts the fog selector into bits 25..29."),
    0x005C592C:("83e01f",MARKER+": Masks the unshifted texture-mode field to five bits."),
    0x005DF6CC:("c1e805",MARKER+": Aligns descriptor bits 5..9 for RGB-selector extraction."),
    0x005DF6EC:("c1e80a",MARKER+": Aligns descriptor bits 10..14 for alpha-selector extraction."),
    0x005DF70C:("c1e80f",MARKER+": Aligns descriptor bits 15..19 for blend-selector extraction."),
    0x005DF72C:("c1e814",MARKER+": Aligns descriptor bits 20..24 for depth/alpha-test extraction."),
    0x005DF74C:("c1e819",MARKER+": Aligns descriptor bits 25..29 for fog-selector extraction."),
    0x005DF76C:("83e1e0",MARKER+": Clears descriptor bits 0..4 before replacing texture mode."),
    0x005DF779:("0b4d08",MARKER+": ORs the supplied texture mode without an additional five-bit mask."),
}

def sha256_file(path):
    d=hashlib.sha256()
    with open(path,"rb") as f:
        for b in iter(lambda:f.read(1024*1024),b""): d.update(b)
    return d.hexdigest()

def body_hash(start,end): return hashlib.sha256(ida_bytes.get_bytes(start,end-start) or b"").hexdigest()

def patched_addresses():
    out=[]
    def visit(ea,_p,_o,_n): out.append("0x%08X"%ea); return 0
    ida_bytes.visit_patched_bytes(0,ida_idaapi.BADADDR,visit); return out

def main():
    report_path=os.path.abspath(idc.ARGV[1]); os.makedirs(os.path.dirname(report_path),exist_ok=True); ida_auto.auto_wait()
    if sha256_file(ida_nalt.get_input_file_path())!=EXPECTED_EXE_SHA256: raise RuntimeError("RF.exe hash mismatch")
    if patched_addresses(): raise RuntimeError("RF.i64 contains patched bytes")
    failures=[]
    for ea,u in sorted(FUNCTIONS.items()):
        f=ida_funcs.get_func(ea)
        if not f or f.start_ea!=ea or f.end_ea!=u["end"]: failures.append("boundary 0x%08X"%ea); continue
        if body_hash(ea,u["end"])!=u["body_sha256"]: failures.append("body 0x%08X"%ea)
        if ida_funcs.get_func_name(ea) not in u["before_names"]+(u["name"],): failures.append("name 0x%08X"%ea)
        if (ida_funcs.get_func_cmt(f,True) or "") not in u["before_comments"]+(u["comment"],): failures.append("comment 0x%08X"%ea)
        collision=ida_name.get_name_ea(idc.BADADDR,u["name"])
        if collision not in (idc.BADADDR,ea): failures.append("collision %s"%u["name"])
    for ea,(expected,comment) in sorted(INSTRUCTIONS.items()):
        if (ida_bytes.get_bytes(ea,ida_bytes.get_item_size(ea)) or b"").hex()!=expected: failures.append("instruction 0x%08X"%ea)
        if (ida_bytes.get_cmt(ea,True) or "") not in ("",comment): failures.append("instruction comment 0x%08X"%ea)
    if failures: raise RuntimeError("Packed-render-state-layout preflight failed: "+"; ".join(failures))
    report={"database":idc.get_idb_path(),"database_saved":False,"input_sha256":EXPECTED_EXE_SHA256,
            "patched_bytes_before":patched_addresses(),"functions":[],"instructions":[]}
    for ea,u in sorted(FUNCTIONS.items()):
        f=ida_funcs.get_func(ea); before_name=ida_funcs.get_func_name(ea); before_comment=ida_funcs.get_func_cmt(f,True) or ""
        if before_name!=u["name"] and not ida_name.set_name(ea,u["name"],ida_name.SN_FORCE|ida_name.SN_NOWARN): raise RuntimeError("Failed name 0x%08X"%ea)
        if before_comment!=u["comment"] and not ida_funcs.set_func_cmt(f,u["comment"],True): raise RuntimeError("Failed comment 0x%08X"%ea)
        report["functions"].append({"address":"0x%08X"%ea,"before_name":before_name,"name":ida_funcs.get_func_name(ea),
            "before_comment":before_comment,"comment":ida_funcs.get_func_cmt(f,True) or "","body_sha256":body_hash(ea,u["end"])})
    for ea,(expected,comment) in sorted(INSTRUCTIONS.items()):
        before=ida_bytes.get_cmt(ea,True) or ""
        if before!=comment and not ida_bytes.set_cmt(ea,comment,True): raise RuntimeError("Failed instruction 0x%08X"%ea)
        report["instructions"].append({"address":"0x%08X"%ea,"bytes":expected,"before_comment":before,"comment":ida_bytes.get_cmt(ea,True) or ""})
    if patched_addresses(): raise RuntimeError("Database gained patched bytes")
    if not ida_loader.save_database(None,0): raise RuntimeError("IDA save failed")
    report["database_saved"]=True; report["patched_bytes_after"]=patched_addresses(); report["failure_count"]=0
    with open(report_path,"w",encoding="utf-8") as f: json.dump(report,f,indent=2,sort_keys=True); f.write("\n")
    print("UNREALRED_PACKED_RENDER_STATE_LAYOUT_ANNOTATED functions=%d instructions=%d failures=0"%(len(FUNCTIONS),len(INSTRUCTIONS)))

try: main(); idc.qexit(0)
except Exception: traceback.print_exc(); ida_idp.process_config_directive("ABANDON_DATABASE=YES"); idc.qexit(1)
