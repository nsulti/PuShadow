# 3D Software Render Engine (Pure C++ & OOP / MiniFB)

A high-performance, multi-threaded 3D Software Graphics Engine built from scratch in pure C++17, bypassing modern graphics APIs like OpenGL, Vulkan, or DirectX.

The project features dynamic 3D rotations, perspective projection, scanline rasterization, soft PCF shadow mapping, an integrated Dear ImGui scene editor, and real-time *Blinn-Phong lighting* (ambient, diffuse, and specular reflections).

---

### ✨ Features / Возможности

1. **Pure Software Rasterization**: Custom implementation of *Bresenham's line algorithm* for wireframes and polygon edge profiling.
2. **Advanced Blinn-Phong Shading**: Real-time computation of vertex and face normals to calculate specular highlights and diffuse light attenuation. The **Material gloss** slider adjusts highlight sharpness from broad to tight (range `1`–`256`, default `128`).
3. **Custom Linear Algebra Pipeline**: Built-in 3D vector maths (`Vector3D` cross products, normalization, dot products) and a 4x4 Matrix operations system (`Matrix_4x4`) for scalable PVM (Projection-View-Model) transformations.
4. **Interactive Scene Editor (Dear ImGui)**: Spawn primitives (`Box`, `Cube`, `Sphere`, `Cylinder`, `Pyramid`), import 3D models with materials and textures via native OS file dialogs (`tinyfiledialogs`), adjust transforms/colors/FOV/sun angles, and toggle grid or outlines in real time.
5. **Lightweight Framebuffer**: Utilizes `MiniFB` only as a fast, cross-platform bridge to display the image.
6. **Clean PNG Export**: One-click timestamped PNG rendering ('stb_image_write') that captures the pure 3D viewport without UI clutter.
7. **Executable files**: Creates an executable on your desktop you can move around.
8. **Optimisation**: Skipping offscreen parts, the FPS boosts. By a lot. Removed hard-coded FPS, and added an accurate FPS counter.
9. ~~An Android version! For all artists who are unable to use a PC where they want to draw.~~ (In the future).

---

### 🛠️ Architecture & Math Engine / Техническое устройство

The rendering pipeline processes vectors mathematically in a strict linear sequence for every frame:
`[Local Space Setup] -> [Model-View Translation via Matrix] -> [Perspective Projection Correction] -> [Normal Mapping / Shading] -> [Polygon Edge Analysis & Fill] -> [Buffer Flush]`

✏️ **Polygon Filling Algorithm**: Uses structured multi-line edge tracking buffers (`left_x`, `right_x`, `left_light`, `right_light`) to scanline-fill triangles/quads while interpolating light gradients linearly.

🤔 **W-Clipping Mitigation**: Implements an implicit division block checking against zero/identity coordinates (`invW = 1 / w_out`) to guarantee seamless projection matrix calculation.

⚡ **Performance**: Highly optimized memory usage and cache locality. Runs on **multiple** cores (thanks, **OpenMP**!) to increase speed and general FPS of the program.

---

### ⌨️ Interactive Controls / Управление

> **Select:** Left-click an object in the viewport or object list. `Ctrl` + click toggles it in the selection. Click empty space to clear the selection.
>
> **Copy/paste/delete:** `Ctrl+C` copies the selection, `Ctrl+V` pastes duplicates, and `Backspace` or `Delete` removes the selection. The Sun cannot be copied or deleted.
>
> **Move:** Drag a selected object to move the whole selection in the camera plane. Choose **Move handles** and drag an X, Y, or Z arrow to constrain movement to that world axis.
>
> **Rotate:** Choose **Rotate rings** and drag a colored ring. Each selected object rotates around its own center, without orbiting the active object. Hold `Shift` while dragging a handle or object for finer control.
>
> **Precision and scale:** Drag the **Position XYZ** or **Rotation XYZ** fields, or `Ctrl` + click a field to type an exact value. These fields apply the active object's change to the selection. To stretch a sphere into an ellipsoid, turn off **Uniform scale** and edit its **Scale XYZ** values. Scale and color affect only the active object.
>
> **Orbit:** Drag empty space with the left mouse button, or drag anywhere in the viewport with the middle or right mouse button.
>
> `MWHEELUP / MWHEELDOWN` (or `+ / -`) — Zoom camera closer or further away.
>
> `▲ / ▼ / ◀ / ▶` — Fine-tune camera Pitch and Yaw via keyboard.
>
> `H` — Toggle **Scene Controls UI** menu (hide it for clean viewing).
>
> `UI Panel` — Spawn objects, duplicate or delete the selection, import 3D models with **+ Model**, tweak lighting, material gloss, and FOV, toggle Grid/Outlines, and export clean PNG screenshots to your system’s **Pictures** folder (hover over the save status to see the full path). **Material gloss** changes the sharpness of specular highlights. It does not add material transparency or refraction.
>
> **Scene save and load.** Use **Save Scene** to write the current objects and scene settings to a `.scene` file, or **Open Scene** to load one. Scene files include object transforms, lighting, camera position, field of view, background color, and Grid/Outlines visibility. **Autosave** is off by default. Toggle it on to save to the current scene file at the selected interval, from 1 to 60 minutes, with 5 minutes as the default. Before choosing a scene file, autosave uses `PuShadow.autosave.scene` in the app’s current working directory.
>
### Supported model formats

| Format | Imported surface data |
| --- | --- |
| Wavefront (`.obj`) | MTL diffuse color (`Kd`) and diffuse texture (`map_Kd`) |
| glTF 2.0 (`.gltf`, `.glb`) | Base-color factor and texture, including embedded images |
| Autodesk FBX (`.fbx`) | Diffuse/base color and texture, including supported embedded images |
| COLLADA (`.dae`) | Diffuse color and texture |
| PLY (`.ply`) | Mesh geometry, plus a diffuse texture when the file provides UVs and a `TextureFile` reference |
| STL (`.stl`) | Mesh geometry only; standard STL has no materials or textures |

Keep external textures, `.mtl` files, and glTF `.bin` files in the paths referenced by the model. For OBJ, a same-named `.mtl` with one material is also recognized when there is no `mtllib` directive. PNG and JPEG are recommended for textures. If a texture is missing or unreadable, the mesh still loads with its base color. Editing **Color** replaces imported colors and textures on that object.

PuShadow imports static meshes and shades them with its existing Blinn–Phong lighting. Animation, transparency, and additional material maps such as normal and metallic/roughness maps are not rendered.

---

### 🚀 Compilation & Launch / Компиляция и запуск

You need CMake 3.22+ and a C++17 compiler. The first configure downloads pinned Assimp and stb sources; the published app does not need those downloads at runtime. OpenMP is optional: it is enabled by default on Linux when supported, and disabled by default on Windows. To compare both modes, configure with `-DPUSHADOW_ENABLE_OPENMP=ON` or `-DPUSHADOW_ENABLE_OPENMP=OFF`. Use a Release build for FPS comparisons.

#### Linux

```bash
git clone https://github.com/nsulti/PuShadow/
git submodule update --init --recursive
cmake -S . -B build
cmake --build build

```

*(Note: On Linux, `tinyfiledialogs` uses `zenity` or `kdialog` at runtime for the native model file picker.)*

#### Windows (PowerShell / MinGW)

```powershell
git clone https://github.com/nsulti/PuShadow/
git submodule update --init --recursive
cmake -S . -B build-windows -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build-windows --parallel
```
The build produces `build-windows/PuShadow.exe` and places a copy and a `PuShadow.lnk` shortcut on your Windows Desktop. Set `-DCUSTOM_OUTPUT_DIR="C:/path/to/folder"` during configuration to publish both files to a different folder. After installation, feel free to remove the cloned folder.

To build and run the import regression tests:

```bash
cmake -S . -B build -DPUSHADOW_BUILD_TESTS=ON
cmake --build build --target model_import_tests
ctest --test-dir build --output-on-failure
```

<details> <summary><b>Old versions.</b></summary>
    
**Alternatively**: If you want older versions to build and compile, run:

```git
git clone --branch (Version here) --recurse-submodules https://github.com/nsulti/PuShadow
```
Then the other installations commands, minus git submodule update.

Be aware, that in older versions, there are no desktop links, and it'll create inside the cloned folder. Also, it'll be "3D_Renderer", not PuShadow.

</details>



---

### 🔧 Playing around

> Generally, `SceneObject::` factory methods are grouped together. To hard-code your own objects into the starting scene, add them in `main()`...But genuinely, why would you do that??

```cpp
scene.push_back(SceneObject::...)
```

> Available builders:

```cpp
CreateBox(name, width, height, length, color); // color is optional, passed as hex: 0x...
CreateCube(name, size, color);                 // box with equal edges
CreateSphere(name, radius, color);             // bol
CreateCylinder(name, radius, height, color);
CreatePyramid(name, baseSize, height, color);
LoadModel(name, filepath, error, scale, color); // auto-centers and grounds the mesh at y = 0
```

> Chainable modifiers:

```cpp
SceneObject::CreateCube("My Cube", 2.0f, 0x00AEFF)
    .setPosition({2.0f, 0.0f, -1.0f})
    .setSize(1.0f, 1.0f, 1.0f) // alternatively, .setSize(1.0f)
    .setName("hey, a new name!");
```

> Engine constants you can tweak at the top of `src/PuShadow.cpp`:

```cpp
// fps & resolution tweaks
const int WIDTH = 1280, HEIGHT = 960;  // internal framebuffer resolution. the renderer should scale with changes
// the fps does strive to be 60.0f, but of course, it can go higher.

// lighting
const float ambient = 0.3f;            // base brightness in shadows (0.0 = pitch black)
int specularExponent = 128;            // UI slider range: 1 to 256

// quality vs speed
const int SHADOW_MAP_SIZE = 1024;      // shadow map resolution. oof cpu its gonna hurt

// colors
int dot_wireframe_color = 0x000000;    // edge outlines and floor grid lines
int floor_shadow_color = 0x505050;     // projected ground shadows
```

---

### 📄 License

This project is licensed under the **GNU GPLv3** — free to fork, hack, break, and explore.

> *Note from the author:* Designed to be deeply analyzed by anyone wishing to build their own custom shapes or fall down the rabbit hole of 3D computer graphics algorithms. 📐✨

### ⚡ UI & Render Screenshots (before update, the new version includes FPS. But I'm too lazy to update the screenshots...So there's that.)




<img width="1260" height="940" alt="image_aa78735439b80b15" src="https://github.com/user-attachments/assets/0a8591c9-8950-4a2f-9407-fa37429a953c" />

#### Empty scene

<img width="1266" height="950" alt="image_9cd871eda84eb109" src="https://github.com/user-attachments/assets/c3b2195f-de3c-4887-8c8f-aa2b37a27eb9" />

#### Pusheen, no outline, no render screenshot

<img width="1280" height="960" alt="render_20261214_173431_412" src="https://github.com/user-attachments/assets/6de0e667-d173-4d55-9f23-4854e9e4b227" />

#### Pusheen, colored, render screenshot. (Removes UI & Outlines. Removing grid is up to user.)

<img width="1280" height="960" alt="render_20261214_173922_115" src="https://github.com/user-attachments/assets/b8ca56a5-a509-4f15-aff9-ab5c99e95d6f" />

### 1 million (not entirely, ~958k) polygon model, render.




**A small optimization: for big poly objects turn off outline mode. You won't regret it.**

#### Addendum on why no performance tests: the tests vary due to amount of objects on the screen, zooming in, rotating and custom .obj files. Though, it does look pretty, yes?

<img width="956" height="720" alt="pusheen" src="https://github.com/user-attachments/assets/2c2254e0-5d3a-4369-8c64-ceea7502b1b5" />

<sub> phat pusheene </sub>
