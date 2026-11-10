// CR: the exe names its PDB by file name only (as the C++ binaries do with /PDBALTPATH), not by the build PC's path.
fn main() {
    if std::env::var("CARGO_CFG_TARGET_ENV").as_deref() == Ok("msvc") {
        println!("cargo:rustc-link-arg-bins=/PDBALTPATH:%_PDB%");
    }
}
