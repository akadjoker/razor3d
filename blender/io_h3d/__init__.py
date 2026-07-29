"""
razor3d .h3d mesh import/export addon.
"""

bl_info = {
    "name": "Razor3D Mesh (.h3d)",
    "author": "Luis Santos (aka djoker)",
    "version": (1, 0, 0),
    "blender": (4, 0, 0),
    "location": "File > Import-Export > Razor3D Mesh (.h3d)",
    "description": "Import/export razor3d's binary .h3d mesh format, incl. v300 lightmap UVs",
    "category": "Import-Export",
}

if "bpy" in locals():
    import importlib
    if "import_h3d" in locals():
        importlib.reload(import_h3d)
    if "export_h3d" in locals():
        importlib.reload(export_h3d)
    if "format" in locals():
        importlib.reload(format)

import bpy
from bpy.props import StringProperty, BoolProperty
from bpy_extras.io_utils import ImportHelper, ExportHelper


class ImportH3D(bpy.types.Operator, ImportHelper):
    """Import Razor3D Mesh (.h3d)"""
    bl_idname = "import_mesh.razor3d_h3d"
    bl_label = "Import Razor3D Mesh"
    bl_options = {'REGISTER', 'UNDO'}

    filename_ext = ".h3d"
    filter_glob: StringProperty(default="*.h3d", options={'HIDDEN'}, maxlen=255)

    def execute(self, context):
        from . import import_h3d
        return import_h3d.load(context, self.filepath)


class ExportH3D(bpy.types.Operator, ExportHelper):
    """Export Razor3D Mesh (.h3d)"""
    bl_idname = "export_mesh.razor3d_h3d"
    bl_label = "Export Razor3D Mesh"
    bl_options = {'REGISTER', 'UNDO'}

    filename_ext = ".h3d"
    filter_glob: StringProperty(default="*.h3d", options={'HIDDEN'}, maxlen=255)
    use_selection: BoolProperty(
        name="Selected Objects Only",
        description="Export only selected mesh objects (uncheck to export the whole scene)",
        default=True,
    )

    def execute(self, context):
        from . import export_h3d
        return export_h3d.save(context, self.filepath, self.use_selection)


def menu_func_import(self, context):
    self.layout.operator(ImportH3D.bl_idname, text="Razor3D Mesh (.h3d)")


def menu_func_export(self, context):
    self.layout.operator(ExportH3D.bl_idname, text="Razor3D Mesh (.h3d)")


classes = (
    ImportH3D,
    ExportH3D,
)


def register():
    for cls in classes:
        bpy.utils.register_class(cls)
    bpy.types.TOPBAR_MT_file_import.append(menu_func_import)
    bpy.types.TOPBAR_MT_file_export.append(menu_func_export)


def unregister():
    bpy.types.TOPBAR_MT_file_import.remove(menu_func_import)
    bpy.types.TOPBAR_MT_file_export.remove(menu_func_export)
    for cls in reversed(classes):
        bpy.utils.unregister_class(cls)


if __name__ == "__main__":
    register()
