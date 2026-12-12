<p align="center">
<img width="240" alt="go" src="https://github.com/user-attachments/assets/b5eedcbd-db0d-42d9-9d5a-5e65efd00053" /> &nbsp;
<img width="240" alt="chess" src="https://github.com/user-attachments/assets/6d88283a-2952-4353-bf6d-665407f43529" /> &nbsp;
<img width="240" alt="bricks" src="https://github.com/user-attachments/assets/097d9da4-8c6c-46db-b757-24c1f5410a33" />
</p>

---

# ESP32 MicroDOS

An advanced, retro-futuristic operating system and interactive environment designed for ESP32 boards with touch display, including: 
* 320x480 E32R40T [https://www.lcdwiki.com/4.0inch_ESP32-32E_Display]
* 240x320 E32R32P [https://www.lcdwiki.com/3.2inch_ESP32-32E_Display] 
* 320x480 JC3248W535C [https://www.aliexpress.com/item/1005007566332450.html]

Unlike typical monolithic microcontroller firmware, **MicroDOS** behaves like a classic 1980s disk operating system with modern AI features. It features a custom multi-statement **BASIC interpreter**, **PicoC interpreter** with MicroDos-specific libraries, **Universal Dynamic Linker/Loader** capable of running precompiled native C binaries from an SD card, an indexed **4-bit Sprite Game Engine**, and a memory-efficient **Ollama LLM live-streaming engine** that can generate BASIC programs and store them in the host system on the fly.

---

## 🌟 Core System Architecture

### 1. Dual Hardware Abstraction Layer (HAL)
MicroDOS supports two highly popular, low-cost smart display paradigms out of the box via compiler flags:
* **Classic CYD (`BOARD_CYD`)**: Targeting CYD variants utilizing 320x480 pixel ST7796 (or 240x320 ILI9341 and ST7789) and SPI-based resistive touch and `TFT_eSPI` register calls.
* **Capacitive High-Res Display (`BOARD_JC3248`)**: Targeting QSPI smart-displays (such as the AXS15231B architecture) over `Arduino_GFX` bound to an I2C capacitive touch grid controller.

### 2. Basic BASIC interpreter (`RUN`)
MicroDOS implements a lightweight BASIC interpreter and program editor accompanied with loading from  and saving to micro SD card.

### 3. PicoC C interpreter (`CRUN`)
MicroDOS implements a lightweight C interpreter (PicoC) with full access to filesystem via stdio.h and fcntl.h, accompanied with graphics.h wrapper for MicroDOS low-level graphics functions. Capable of running non-compiled C files from micro SD card or, if invoked without parameters, as a complex command shell.

### 4. Universal Dual-Segment Relocation Loader (`EXEC`)
A feature typically reserved for full application-class processors. MicroDOS breaks the flat-memory constraint of microcontrollers by acting as an on-device **Dynamic Linker & Loader** for custom `.BIN` files compiled on a PC:
* **Phase 1 (Literal Pool Patches):** Scans instruction tracks block-by-word inside isolated IRAM staging spaces, capturing relative file offsets and updating them to absolute physical addresses allocated on the ESP32 instruction bus (`MALLOC_CAP_EXEC`).
* **Phase 2 (GOT Table Mapping):** Crawls the application's internal Global Offset Table (GOT) lookup grid to update indirect function pointers and global variables before spinning up a standalone, stack-guarded, runtime isolated FreeRTOS thread worker. **[UPDATE]** Since GOT tables are completely empty when using latest versions of linker script, this part is left in the code only in hopes it might help a lost soul looking for clues.

### 5. AI Stream Engine & Autonomous Code Harvesting
MicroDOS implements a lightweight token streaming state-machine that communicates with localized or remote **Ollama AI Servers**.
* **JSON Stream Tunneling:** Instead of inflating the memory footprint with heavy JSON string parsers, it parses network socket buffers byte-by-byte, using a sliding memory footprint window (`memmove`) to roll old history lines outward once bounds thresholds fill up.
* **Code Injection Hook:** When contextually bound to `coder` mode, the terminal monitors incoming markdown tags. Encountering a ````basic```` markdown code block causes the OS to dump active interpretation tracks, capture the coming AI stream verbatim, and automatically inject the code into memory line-by-line via `storeLine()`. **The AI can rewrite the terminal program while it runs.**

---

<p align="center">
<img width="360" alt="ollama_c" src="https://github.com/user-attachments/assets/1fdc3b57-a5eb-48b2-96aa-fba67de17762" /> &nbsp;
<img width="360" alt="ollama-basic" src="https://github.com/user-attachments/assets/8ec660be-5760-4863-8e8a-260bddc49c5b" />
</p>

---

### 6. 4-Bit Color Sprite & Game Matrix
To maintain fluid, zero-flicker rendering loops under rigorous RAM constraints, MicroDOS includes a specialized graphics compositor:
* **Indexed Color Compression:** Uses a 16-color global fixed-index palette matrix, shrinking active image requirements down to 4 bits per pixel.
* **Dirty-Rect Eraser Engine:** Sprites track their historical coordinate intersections. Rather than wiping the display buffer on ticks, the system automatically uses hardware-accelerated RLE decompression to restore *only* the specific background slices altered by moving graphics before blitting new structures.
* **Chroma-Key Transparency:** Absolute color block Index 15 (`TFT_DARKGREY`) behaves as a mask bypass. The blitter maps coming pixel indices sequentially, dropping operations on Index 15 coordinates to allow background transparency.

---

<p align="center">
<img width="360" alt="spredit" src="https://github.com/user-attachments/assets/5a37ab89-8b3b-4764-abe2-6c72fa05ce1d" /> &nbsp;
<img width="360" alt="pac" src="https://github.com/user-attachments/assets/b366e877-a8fe-4d55-a399-ee08a986a43e" />
</p>

---

## ⌨️ Built-in Shell Utility Dictionary

Run these commands directly inside the interactive touch console interface:

| Command | Classification | Functional Profile Description |
| :--- | :--- | :--- |
| `HELP` | System | Displays the system command vocabulary matrix grouped by utility type. |
| `FREE` | System | Queries the Espressif system API heap space counters to dump live available memory bytes. |
| `DIR` | Storage | Scans the file directory tree on the micro SD card, rendering names and explicit byte allocations. |
| `LOAD <file>` | Storage | Loads .BAS file from the micro SD card into program memory. |
| `LOAD$ <file>` | Storage | Loads text file from the micro SD card and displays it on screen. |
| `SAVE <file>` | Storage | Saves contents of program memory to .BAS file on the micro SD card. |
| `SAVE$ <file>` | Storage | Saves content of complete display buffer to the micro SD card as text file. |
| `DELETE <file>` | Storage | Deletes a file from the micro SD card. |
| `EDIT <file>` | Storage | Launches a modal line-by-line interactive text utility allowing engineers to build, list, append, or patch scripts on the fly. |
| `LIST [r1, r2]`| Interpreter | Outputs lines matching target script ranges stored inside the interpretation buffer stack. |
| `CRUN [file]` | Interpreter | Dispatches the text C interpreter engine, executing SD-stored `.C` files line by line, or running as an interactive shell. |
| `RUN [file]` | Interpreter | Dispatches the text BASIC interpreter engine, executing local or SD-stored `.BAS` files line by line. |
| `NEW` | Interpreter | Clears BASIC program memory. |
| `EXEC <binary>`| Native | Commands the dynamic linker to resolve, relocate, inject, and launch native precompiled compiled applications. |
| `DUMP / DUMPS` | Forensic | Emulates the classic hex-dump inspector, generating binary matrix hexadecimal tracks or readable printable ASCII sweeps. |
| `IMVIEW <file>, x, y`| Multimedia | Displays 16bit or 4bit color JPEG file from the micro SD card straight onto display buffers. |
| `VI [file]`| Storage | Launches vi-like full-screen editor capable of editing large files. |

---

<p align="center">
<img width="360" alt="help" src="https://github.com/user-attachments/assets/f00c9d37-d9c1-4132-8c63-5d2700cf5482" /> &nbsp;
<img width="360" alt="console" src="https://github.com/user-attachments/assets/d4507cff-4386-4385-8cde-92a2d9c32316" />
</p>

---

## 🛠️ App Ecosystem & Compiling Native Binaries

You can develop high-performance native apps for MicroDOS inside standard IDEs (like VS Code) using the provided PlatformIO SDK layout structure.

### 1. App SDK Framework [`api/inlude/microdos_api.h`](docs/README_api.md)
Native applications interface with the operating system through a unified BIOS jump table vector map. It features all needed overrides to ensure you can use standard memory structures safely without bloating the heap or running into alignment erorrs:

### 2. 3D Drawing Helpers [`api/include/microdos_3d.h`](docs/README_3d.md)
Helpers for rendering, scaling and morphing or wireframe objects.

### 3. String Utilities [`api/include/microdos_util.h`](docs/README_util.md)
String utilities, replacement for missing standard library functions.

### 4. **[DEPRECATED]** Integer Math Helpers [`api/include/microdos_math.h`]
Integer math functions, replacement for missing standard library functions.

### 5. **[DEPRECATED]** Floating Point Math Helpers [`api/include/microdos_fmath.h`]
Floating point math functions, replacement for missing standard library functions.

---

## 🚀 Getting Started

### Hardware Requirements
* **ESP32 Cheap Yellow Display (CYD) Clone** (E32N40T)
    or **JC3248W535C capacitive variant**
    or **adjust platformio.ini for specific ESP32 board**
* Micro SD card (FAT32 formatted).
* *Optional:* A `/WIFI.CFG` file stored on the SD root directory containing your network credentials (SSID on line 1, password on line 2) to unlock automated fallback network card provisioning.

### Flashing the OS
1. Clone this repository down to your computer workspace.
2. Open the host workspace directory using **PlatformIO**.
3. Select your hardware target environment layout profile flags inside the main configuration files (`cyd` or `jc`).
4. Connect your hardware target over USB, build, and flash.

### Flashing the OS (Linux console)
1. Connect your hardware target over USB
2. execute:
```bash
git clone git@github.com:pbozin/ESP32-MICRO-DOS.git
cd ESP32-MICRO-DOS
pio run -e cyd --target upload
```

### ⚡ One-Click Browser Installer
**[Launch ESP32 MicroDOS Web Flasher](https://pbozin.github.io/ESP32-MICRO-DOS/docs/)** *(Requires Chrome, Edge, or Opera)* 

---

## 📄 License
This project is open-source software licensed under the terms of the **MIT License**. Check out the `LICENSE` file template for comprehensive legal guidelines.
