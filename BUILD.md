# Build Instructions

This project uses CMake to build with Gurobi linking support.

## Prerequisites

- CMake 3.10 or higher
- A C++ compiler (clang on macOS)
- Gurobi installed

## Building

### Initial Setup

1. Create a build directory:
```bash
mkdir build
cd build
```

2. Configure CMake:
```bash
cmake ..
```

If your Gurobi installation is in a non-standard location, specify it:
```bash
cmake -DGUROBI_HOME=/path/to/gurobi ..
```

Or set the environment variable instead:
```bash
export GUROBI_HOME=/path/to/gurobi
cmake ..
```

### Building the Project

After configuration, build the project:
```bash
cmake --build .
```

Or use make directly:
```bash
make
```

## Output

- **Binary**: `build/bin/enclosed`
- **Object files**: `build/obj/`

## Adding Source Files

Add `.cpp`, `.cc`, or `.cxx` files to the `src/` directory. They will be automatically picked up by CMake on the next build.

## Customizing

To change the executable name, modify the `project(enclosed)` line in `CMakeLists.txt` or update the binary name in the `add_executable()` call.

## Troubleshooting

If CMake can't find Gurobi:
1. Verify your Gurobi installation path
2. Check that `gurobi_c.h` exists in `{GUROBI_HOME}/include`
3. Check that `libgurobi.a` or `libgurobi.dylib` exists in `{GUROBI_HOME}/lib`
4. Set `GUROBI_HOME` explicitly when running cmake
