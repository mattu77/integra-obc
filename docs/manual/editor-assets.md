# OBC Editor: materials, texts and images {#editor-assets}

Scenes use assets that are stored in the database next to them: materials, fonts,
images and geometries. A scene only refers to them, so one image or font serves many
scenes, and replacing it in the database changes every scene that uses it. This chapter
says where each kind of asset comes from, how it gets into a scene and how to store your
own; the fields of the property pages are described in the
[property editors](#editor-properties) chapter, the Asset View in
[the database browser](#editor-asset-view).

| Asset | Asset View tab | Used by | Made by |
|---|---|---|---|
| Material | **M** Materials (Classic) | Legacy scenes | saving a container's material |
| Material definition | **MD** Material Definitions | Modern scenes | saving a container's material |
| Font (classic) | **F** Fontstyles (Classic) | Legacy texts | archives and other databases |
| Font file, font face | **FL** Font files, **FF** Font faces | Modern texts | [Font Management](#editor-assets-fonts) or the Import window |
| Image | **I** Images | textures, image slots | the Import window or a drop from the file manager |
| Geometry | **G** Geometries | containers | OBJ import, saving a container's geometry |

## Materials and material definitions {#editor-assets-materials}

**Legacy scenes** use classic **materials**: ambient, diffuse, specular and emissive
colours, shininess and alpha ([Material (Legacy)](#editor-props-material-legacy)).
**Modern scenes** use **material definitions** — PBR, Phong or Invisible materials with
their maps ([Materials of Modern scenes](#editor-props-material-modern)). A classic
material cannot be given to a container of a Modern scene, nor a material definition to a
Legacy one; the status bar says so when you try.

**Using a stored material.** Open the **M** or **MD** tab of the Asset View and drag the
material onto a container's row in the Scene Tree (it replaces the container's
material) or onto the material field of a property page. A material cannot be dropped on
the empty space of the tree: drop it on a container. In a Modern scene the material page's
**Reference** switch then shows that the container is linked to the stored material
definition.

**Storing a container's material.** Drag the material icon of a container's row in the
Scene Tree onto a folder of the Asset View (or onto the files of the open folder). The
editor asks for the name (**Save Material** or **Save Material Definition**: *Enter a
name for the material.*; the container's name is proposed). Names may not contain
`$ / \ @ * ? % " { }`; spaces become `_`. When the folder already has a material of that
name, the editor asks before it overwrites it. The material must come from the scene that
is open in the editor.

The **MA** tab (Materials Advanced) lists advanced materials that a database may hold;
OBC shows them, but they cannot be assigned to a container.

## Texts and fonts {#editor-assets-texts}

A text is a container with a text geometry. Add one from the Plugins panel, or drop a font on the empty space of the Scene Tree: a new container
with a text in that font is made. The text, its font and its layout are edited on the
[Text](#editor-props-text) page.

Legacy and Modern texts use different fonts:

* **Legacy texts** use classic **fonts** (the **F** tab). Each is a complete font style
  made for the classic text engine. They come into a database with archives or from other
  databases; OBC does not make new ones.
* **Modern texts** use **font faces** (the **FF** tab): the faces (Regular, Bold, Italic …)
  of a **font file** (the **FL** tab) such as a TrueType or OpenType file. Font files are
  imported with [Font Management](#editor-assets-fonts) or the
  [Import](#editor-import) window, which create the font file and its faces.

To give a text another font, drop a font (Legacy) or a font face (Modern) on the
container's row or on the **Font** slot of its Text page; a Modern text can also choose
the family and style by name on the page. A classic font is refused by a Modern text and
a font face by a Legacy text, with a message. A font *file* cannot be assigned: drop one
of its faces.

## Font Management {#editor-assets-fonts}

The **Font Management** panel ([docks](#editor-dock-font-management); show it with the
**Docks** submenu of the main menu) imports font files and shows the fonts the Renderer can use.

![Font Management: a font file ready to be imported](images/editor-assets-fonts-import.png){width=80%}

**Import Fonts.** Drop font files (`.ttf`, `.otf`, `.ttc`, `.pfb`) on the list or press
**Add…** to choose them (**Add Font Files**). Each file gets a row with its **File**,
**Family**, **Style** and **Status**: **Reading…**, **Ready**, **Importing…**,
**Imported**, **Already imported** (the database has this font) or **Failed:** with the
reason. **Remove** takes the selected rows off the list; **Import** imports every file that
is ready, and the line under the list sums up (**… imported, … failed.**). Fonts are
imported into the database folder set in the Renderer's configuration (`/Fonts` unless it
was changed).

![Font Management: the fonts of the database](images/editor-assets-fonts-browse.png){width=80%}

**Browse Fonts** lists every font face the Renderer knows, with its **Family**, **Style**
and the **File** it comes from; click a column header to sort. The list is read again
after an import. The Renderer keeps its list of fonts until it is told to read it again:
**Refresh** does that, for example after fonts were imported by another editor.

To use a font, drag its face from the **Browse Fonts** list (several faces can be
selected and dragged at once) or from the **FF** tab of the Asset View onto a container's
row, the empty space of the Scene Tree or a **Font** slot, or choose it by name on the
Modern [Text](#editor-props-text) page.

## Images and textures {#editor-assets-images}

**Getting images into the database.** Use the [Import](#editor-import) window (type
**Images**) or drag image files from the file manager onto a folder of the Asset View.
PNG, JPEG, TIFF, BMP, TGA and the other formats the system can read are accepted. The
**Compression** of the Import window (or the question asked for a drop) chooses how the
image is stored on the graphics card: **Select Automatically**, **None** (full quality),
**DXT1** or **DXT5** (smaller, with some loss; DXT5 keeps a smooth alpha channel).

**Using an image.**

* Drop it on a container's row in the Scene Tree: in a Legacy scene it becomes the
  container's [texture](#editor-props-texture), in a Modern scene an image material.
* Drop it on the empty space of the tree: a new container is made for each image, named
  after it.
* Drop it on an image slot of a property page — a texture slot, a map of a PBR or Phong
  material, an image field of a plugin or script. Double-clicking a filled slot shows the image
  in the Asset View.

The Asset View shows images as thumbnails, and the properties panel shows the size of
the file and a larger preview. **Export…** in its menu writes images back to files
([Exporting](#editor-asset-export)).

## Geometries {#editor-assets-geometries}

A geometry asset is a stored 3D object: an imported model or the geometry of a container
saved from a scene. (Geometry *plugins* — cubes, spheres, texts and the like — are not
assets; they are added from the [Plugins panel](#editor-plugins-panel).)

**Importing.** Import `.obj` files with the [Import](#editor-import) window (type
**Geometries**) or by dropping them on the Asset View. With **OBJ: import the textures of
the MTL file** the images the OBJ's material file names are imported too. Whole scenes
with several objects, materials and animation are imported from FBX files (type
**Scenes**).

**Using a geometry.** Drop it on a container's row in the Scene Tree to replace the
container's geometry, or on the empty space to make a new container for each geometry.

**Storing a container's geometry.** Drag the geometry icon of a container's row onto a
folder of the Asset View. The editor asks for the name (**Save Geometry**: *Enter a name
for the geometry.*), with the same rules as for materials, and asks before it overwrites
a geometry of that name. The geometry must come from the scene that is open in the editor.

**Export…** in the Asset View writes geometries as OBJ files through the connected OBC
Renderer ([Exporting](#editor-asset-export)).
