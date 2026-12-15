# Pre-build script: map local directories out of __FILE__ strings (assert messages etc.)
# so release images do not carry the builder's home directory or user name.
Import("env")
import os

maps = {
    env.subst("$PROJECT_PACKAGES_DIR"): "pio",
    env.subst("$PROJECT_DIR"): ".",
}
flags = []
for path, repl in maps.items():
    path = os.path.abspath(path)
    for form in {path, path.replace("\\", "/")}:
        flags.append("-fmacro-prefix-map=%s=%s" % (form, repl))
env.Append(CCFLAGS=flags)
