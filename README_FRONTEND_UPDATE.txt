Kora Language Studio - Frontend Update

Contents
- app.py: complete updated frontend application
- tests/test_gui_diagnostics.py: headless GUI tests for diagnostic navigation, filtering,
  display cap, cursor status, lexical error details, and click-to-jump highlighting

Install
1. Back up your current app.py.
2. Replace the project's app.py with this app.py.
3. Copy the tests folder into the project root (merge it if it already exists).
4. Keep koracore.dll in one of the locations already supported by app.py:
   - beside app.py
   - in the current working directory
   - one directory above app.py

Run the application
    python app.py

Run GUI tests (from the project root)
    python -m unittest discover -s tests -v

Requirements
- Python
- PySide6
- The GUI tests do not call the native compiler API and do not require koracore.dll.
  The application itself still requires a built koracore.dll to perform analysis.

Compatibility note
The current ctypes structures and the temporary semantic-demo checkbox/data are kept
unchanged pending finalized C API.