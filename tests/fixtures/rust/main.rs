extern crate serde;
use std::{fs, io::{self, Read as R}, path::*};
pub use ::anyhow::Result;
use crate::inner::Thing as _;
// use not::an_import;

fn f() {
    use rand::Rng;
    let s = "use not::an_import;";
}

my_test!(name, |dir| {
    use std::ffi::OsStr;
});

macro_rules! m {
    ($t:ident) => {{ use std::$t; use std::io::Write; }};
}
