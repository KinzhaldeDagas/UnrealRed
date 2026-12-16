"""Read-only probe for RF mission-target UID registries and their runtime owners."""

import hashlib

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_name
import ida_nalt
import ida_segment
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

FOCUSED_FUNCTIONS = (
    # Registry and trigger-family neighborhood.
    0x004750C0,
    0x004755E0,
    0x00475750,
    0x00475830,
    0x00475A50,
    0x00475C60,
    0x00475CA0,
    0x00475CE0,
    0x00475D20,
    0x00475D70,
    0x00475E80,
    0x00475EE0,
    0x00477D30,
    0x00477EC0,
    0x00477770,
    # Four adjacent UID registries and their initialization/loader neighborhood.
    0x004780B0,
    0x00478760,
    0x004787C0,
    0x00478820,
    0x00478880,
    0x004788E0,
    0x00478960,
    0x004789F0,
    0x00478A40,
    # Known light owner and the other mutation owners reached by Remove_Object.
    0x0047B8F0,
    0x0047BEB0,
    0x0047E990,
    0x0047FC70,
    0x0047B080,
    0x0047B440,
    0x0047B7A0,
    0x004C1010,
    0x004C1120,
    0x004C1160,
    0x004C1190,
    0x004C1240,
    0x004C13A0,
    0x004C1410,
    0x004CB200,
    0x004CD520,
    0x004CDAA0,
    0x004CDF40,
    0x004CE040,
    0x004CE070,
    0x004CE0B0,
    0x004CE0D0,
    0x004CE0F0,
    0x004CE260,
    0x004CE380,
    0x004CEC90,
    # RFL section readers that populate the candidate registries.
    0x0047E800,
    0x004829E0,
    0x00483280,
    0x004836C0,
    # Mission dispatchers that consume these registries.
    0x004F73F0,
    0x004F74A0,
    0x004FB980,
    0x004FBD50,
    0x004FBF40,
    0x004FBFB0,
    0x004FCFB0,
    0x004FD0F0,
    0x004FD150,
    0x004FCD70,
    0x004FB3C0,
    0x004FC670,
    0x004FE940,
    0x004FFFD0,
    0x00500070,
    0x00500090,
    0x00500360,
)


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as input_file:
        for chunk in iter(lambda: input_file.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def describe_function(ea):
    function = ida_funcs.get_func(ea)
    start = function.start_ea if function else ea
    return "%s@0x%08X" % (ida_name.get_name(start) or "<unnamed>", start)


def decompile(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return "<no function>"
    try:
        return str(ida_hexrays.decompile(function.start_ea))
    except ida_hexrays.DecompilationFailure as error:
        return "<decompile failed: %s>" % error


def string_at(ea):
    value = ida_bytes.get_strlit_contents(ea, -1, idc.STRTYPE_C)
    if not value:
        return ""
    return value.decode("utf-8", errors="replace")


def function_data_refs(function):
    refs = set()
    strings = set()
    for item_ea in idautils.FuncItems(function.start_ea):
        for ref_ea in idautils.DataRefsFrom(item_ea):
            segment = ida_segment.getseg(ref_ea)
            if not segment:
                continue
            refs.add(ref_ea)
            text = string_at(ref_ea)
            if text:
                strings.add((ref_ea, text))
    return sorted(refs), sorted(strings)


def print_function(ea):
    function = ida_funcs.get_func(ea)
    print("\nFUNCTION %s" % describe_function(ea))
    if not function:
        print("<missing function>")
        return

    print("CALLERS")
    callers = set()
    for xref in idautils.XrefsTo(function.start_ea, 0):
        parent = ida_funcs.get_func(xref.frm)
        parent_ea = parent.start_ea if parent else xref.frm
        key = (parent_ea, xref.frm)
        if key in callers:
            continue
        callers.add(key)
        print(
            "  from=%s call=0x%08X line=%s"
            % (describe_function(parent_ea), xref.frm, idc.generate_disasm_line(xref.frm, 0) or "")
        )

    print("CALLEES")
    callees = set()
    for item_ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(item_ea, 0):
            target = ida_funcs.get_func(target_ea)
            if not target or target.start_ea in callees:
                continue
            callees.add(target.start_ea)
            print(
                "  target=%s call=0x%08X line=%s"
                % (describe_function(target.start_ea), item_ea, idc.generate_disasm_line(item_ea, 0) or "")
            )

    data_refs, strings = function_data_refs(function)
    print("DATA_REFS")
    for ref_ea in data_refs:
        print(
            "  ea=0x%08X name=%s segment=%s"
            % (
                ref_ea,
                ida_name.get_name(ref_ea) or "",
                ida_segment.get_segm_name(ida_segment.getseg(ref_ea)) or "",
            )
        )
    print("STRINGS")
    for ref_ea, text in strings:
        print("  ea=0x%08X text=%r" % (ref_ea, text))
    print("PSEUDOCODE")
    print(decompile(function.start_ea))


def print_data_ref_owners():
    refs = set()
    for ea in FOCUSED_FUNCTIONS:
        function = ida_funcs.get_func(ea)
        if not function:
            continue
        function_refs, _ = function_data_refs(function)
        for ref_ea in function_refs:
            segment = ida_segment.getseg(ref_ea)
            if segment and ida_segment.get_segm_name(segment) in (".data", ".rdata"):
                refs.add(ref_ea)

    print("\nDATA_REFERENCE_OWNERS")
    for ref_ea in sorted(refs):
        owners = set()
        for xref in idautils.XrefsTo(ref_ea, 0):
            function = ida_funcs.get_func(xref.frm)
            if not function:
                continue
            owners.add(function.start_ea)
        if not owners:
            continue
        print(
            "DATA ea=0x%08X name=%s owners=%d"
            % (ref_ea, ida_name.get_name(ref_ea) or "", len(owners))
        )
        for owner_ea in sorted(owners):
            print("  %s" % describe_function(owner_ea))


ida_auto.auto_wait()
input_path = ida_nalt.get_input_file_path()
input_hash = sha256_file(input_path)
print("RF_WORLD_UID_OWNERSHIP_PROBE")
print("INPUT path=%s sha256=%s" % (input_path, input_hash))
if input_hash != EXPECTED_SHA256:
    raise RuntimeError("RF.exe hash mismatch")

for function_ea in FOCUSED_FUNCTIONS:
    print_function(function_ea)
print_data_ref_owners()
idc.qexit(0)
