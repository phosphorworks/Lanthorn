<!-- SPDX-FileCopyrightText: 2026 Phosphor Works Team -->
<!-- SPDX-License-Identifier: LGPL-2.1-or-later -->

# lanthorn-core

`lanthorn-core` is the reusable core library for Lanthorn. It provides version metadata and shared non-UI greeter code that Lanthorn and companion tools link against.

## Responsibility

`lanthorn-core` owns library version metadata and reusable non-UI greeter logic. It leaves the Qt Quick greeter UI, application entry point, and desktop packaging to `lanthorn/`.

## Key types

| Type | What it does |
| --- | --- |
| `LanthornCore::version()` | Gives the version of the library. |

## Use

```cmake
find_package(LanthornCore REQUIRED)
target_link_libraries(myapp PRIVATE LanthornCore::LanthornCore)
```

```cpp
#include <LanthornCore/Version.h>

const QString v = LanthornCore::version();
```

## Dependencies

- Qt 6 Core
