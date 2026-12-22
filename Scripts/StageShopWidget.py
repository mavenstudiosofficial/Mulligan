"""Stage the UE 5.5 WBP_Shop transaction graph for validation before replacing the package.

Run with UnrealEditor-Cmd ProjectSneak.uproject -run=pythonscript -script=<absolute-path-to-this-file>
after compiling the Editor module. The commandlet never overwrites Content.
"""
from pathlib import Path
from hashlib import sha256
import ctypes as c
import shutil
import unreal as u

project = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
directory = project / 'Saved/ShopTransactionQA'
directory.mkdir(exist_ok=True, parents=True)
pkg = '/Game/ProjectSneak/Blueprints/UI/Card/WBP_Shop'
source = project / 'Content/ProjectSneak/Blueprints/UI/Card/WBP_Shop.uasset'
expected = 'CC99F5D52C4F7A29B91BC5847A9D218CEF5D65F9BE9447A7B9728F73FB7AE233'
assert u.SystemLibrary.get_engine_version().startswith('5.5.'), 'Requires Unreal Engine 5.5 on Windows'
assert sha256(source.read_bytes()).hexdigest().upper() == expected, 'Review the changed widget before editing'
shutil.copyfile(source, directory / 'WBP_Shop.before')

# The Python editor bindings do not expose K2 pin wiring in UE 5.5.
P, I, B, S = c.c_void_p, c.c_int32, c.c_bool, c.c_wchar_p

def api(dll, name, result, *args):
    function = getattr(c.WinDLL('UnrealEditor-' + dll + '.dll'), name)
    function.restype = result
    function.argtypes = list(args)
    return function

find = api('CoreUObject', '?StaticFindObject@@YAPEAVUObject@@PEAVUClass@@PEAV1@PEB_W_N@Z', P, P, P, S, B)
make_name = api('Core', '??0FName@@QEAA@PEB_WW4EFindName@@@Z', P, P, S, I)
find_property = api('CoreUObject', '?FindPropertyByName@UStruct@@QEBAPEAVFProperty@@VFName@@@Z', P, P, P)
copyout = api('CoreUObject', '?CopyCompleteValueToScriptVM_InContainer@FProperty@@UEBAXPEAXPEBX@Z', None, P, P, P)
copyin = api('CoreUObject', '?CopyCompleteValueFromScriptVM_InContainer@FProperty@@UEBAXPEAXPEBX@Z', None, P, P, P)
guid = api('Engine', '?CreateNewGuid@UEdGraphNode@@QEAAXXZ', None, P)
add = api('Engine', '?AddNode@UEdGraph@@UEAAXPEAVUEdGraphNode@@_N1@Z', None, P, P, B, B)
reconstruct = api('BlueprintGraph', '?ReconstructNode@UK2Node@@UEAAXXZ', None, P)
set_function = api('BlueprintGraph', '?SetFromFunction@UK2Node_CallFunction@@UEAAXPEBVUFunction@@@Z', None, P, P)
set_property = api('BlueprintGraph', '?SetFromProperty@UK2Node_Variable@@QEAAXPEBVFProperty@@_NPEAVUClass@@@Z', None, P, P, B, P)
find_pin = api('Engine', '?FindPin@UEdGraphNode@@QEBAPEAVUEdGraphPin@@PEB_WW4EEdGraphPinDirection@@@Z', P, P, S, I)
schema = api('Engine', '?GetSchema@UEdGraph@@QEBAPEBVUEdGraphSchema@@XZ', P, P)
connect = api('BlueprintGraph', '?TryCreateConnection@UEdGraphSchema_K2@@UEBA_NPEAVUEdGraphPin@@0@Z', B, P, P, P)
mark = api('UnrealEd', '?MarkBlueprintAsStructurallyModified@FBlueprintEditorUtils@@SAXPEAVUBlueprint@@@Z', None, P)
unlink = api('Engine', '?BreakLinkTo@UEdGraphPin@@QEAAXPEAV1@_N@Z', None, P, P, B)
delete = api('UnrealEd', '?RemoveNode@FBlueprintEditorUtils@@SAXPEAVUBlueprint@@PEAVUEdGraphNode@@_N@Z', None, P, P, B)

def ptr(obj):
    path = obj if isinstance(obj, str) else obj.get_path_name()
    result = find(None, None, path, False)
    assert result, path
    return result

def prop(owner, key):
    buf = c.create_string_buffer(32)
    make_name(buf, key, 0)
    result = find_property(ptr(owner), buf)
    assert result, (owner, key)
    return result

def node(graph, name):
    found = u.find_object(graph, name)
    assert found, (graph, name)
    return found

def pin(obj, name):
    result = find_pin(ptr(obj), name, 2)
    assert result, (obj, name)
    return result

def wire(a, out_name, b, in_name):
    assert connect(schema(ptr(graph)), pin(a, out_name), pin(b, in_name)), (a, out_name, b, in_name)

def make_node(kind, x, y):
    cls = u.load_class(None, '/Script/BlueprintGraph.K2Node_' + kind)
    new = u.new_object(cls, outer=graph)
    guid(ptr(new))
    add(ptr(graph), ptr(new), False, False)
    for key, val in [('NodePosX', x), ('NodePosY', y)]:
        copyin(prop(cls, key), ptr(new), c.byref(I(val)))
    return new

def n(key):
    return node(graph, 'K2Node_' + key)

def call(name, x, y):
    fn = make_node('CallFunction', x, y)
    set_function(ptr(fn), ptr('/Script/ProjectSneak.ShopSystem:' + name))
    reconstruct(ptr(fn))
    sub = make_node('GetSubsystem', x - 375, y + 110)
    template = node(node(bp, 'InitShop'), 'K2Node_GetSubsystem_0')
    subclass = c.create_string_buffer(24)
    cls = prop(template.get_class(), 'CustomClass')
    copyout(cls, subclass, ptr(template))
    copyin(cls, ptr(sub), subclass)
    reconstruct(ptr(sub))
    wire(sub, 'ReturnValue', fn, 'self')
    player = make_node('VariableGet', x - 305, y + 180)
    skel = node(bp.get_outer(), 'SKEL_WBP_Shop_C')
    set_property(ptr(player), prop(skel, 'Player'), True, ptr(skel))
    reconstruct(ptr(player))
    wire(player, 'Player', fn, 'Player')
    return fn

bp = u.load_asset(pkg)
bp.modify()
graph = u.BlueprintEditorLibrary.find_event_graph(bp)
graph.modify()
for kind, ids in [('CallFunction', [3, 5, 8, 9, 10, 11, 12, 13, 14, 15]),
                  ('PromotableOperator', [3, 5]), ('VariableGet', [0, 3, 4, 5, 6, 7]),
                  ('Knot', [2, 6, 7]), ('FormatText', [0, 1]), ('MacroInstance', [0])]:
    for i in ids:
        delete(ptr(bp), ptr(n(kind + '_' + str(i))), True)
buy = call('RequestPurchase', 1840, 490)
self_node = make_node('Self', 1610, 760)
reconstruct(ptr(self_node))
wire(self_node, 'self', buy, 'ShopWidget')
for i in [1, 2]:
    wire(n('IfThenElse_' + str(i)), 'then', buy, 'execute')
wire(n('CustomEvent_2'), 'ShopItemData', buy, 'Item')
wire(n('CustomEvent_2'), 'Pack', buy, 'Pack')
choose = call('ChooseReward', 960, 1700)
for key, port in [('then', 'execute'), ('Card', 'Card'), ('Gem', 'Gems')]:
    wire(n('CustomEvent_3'), key, choose, port)
close = call('CloseShop', -390, 2660)
event = n('CustomEvent_1')
focus = n('CallFunction_16')
event.modify()
focus.modify()
unlink(pin(event, 'then'), pin(focus, 'execute'), True)
wire(event, 'then', close, 'execute')
wire(close, 'then', focus, 'execute')
mark(ptr(bp))
u.BlueprintEditorLibrary.compile_blueprint(bp)
status = c.c_uint8()
copyout(prop(bp.get_class(), 'Status'), c.byref(status), ptr(bp))
assert status.value == 3, ('Blueprint failed clean compile', status.value)
dest = directory / source.name
u.SystemLibrary.execute_console_command(None, f'OBJ SAVEPACKAGE PACKAGE="{pkg}" FILE="{dest.as_posix()}" SILENT=true')
assert dest.is_file() and dest.stat().st_size > 20000
assert sha256(source.read_bytes()).hexdigest().upper() == expected
task = u.AssetExportTask()
task.object = graph
task.filename = str(directory / 'WBP_Shop.t3d')
task.exporter = u.ObjectExporterT3D()
task.automated = True
task.prompt = False
task.replace_identical = True
assert u.Exporter.run_asset_export_task(task)
u.log('SHOP Author staged ' + sha256(dest.read_bytes()).hexdigest().upper())
