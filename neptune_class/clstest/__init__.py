"""The class test suites' shared harness.

A class's suite lives in classes/<class>/tests/ and keeps its own harness package for what is its own
(its sources, its host entry points, its fixtures, its rules); what every suite needs is here:

    framework   the class framework's paths, and the blocks a class compiles in
    toolchain   the toolchain image, and the NDK headers taken from it for the host build
    hostbuild   building class files on the host, with the sanitizers, and the ASan runtime for Python
    gates       the code gates: complexity, duplication, kernel-doc, the Pure/Ports header
    coverage    coverage per file against the gates for pure and ports files
    m68k        a libnix program built in the toolchain image and run under vamos
    whitebox    an old class's own functions, compiled out of its class file by their folds, with host
                models of Exec and neptune.library (whitebox/), for a class not yet split into Pure and
                Ports files; and neptune.library's own, with the Exec model (whitebox/library/)

A suite's harness/__init__.py puts neptune_class/ on sys.path, so its modules import these as
`from clstest import ...`.
"""
