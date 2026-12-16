import React, { useState, useEffect as effect } from 'react';
import * as path from "path";
import './side-effect.css';
import {} from 'empty';
export { a, default as b } from './re-export';
export * from './all';
export * as ns from './named-all';
const fs = require('fs');
const { join, resolve: r, sep = '/' } = require("path");
const promises = require('fs').promises;
require.resolve('eslint');
require(computed);
require(`with-${computed}`);
other.require('not-an-import');
// import x from 'not-an-import'
const s = "import x from 'not-an-import'";
async function f() {
  await import(/* webpackChunkName: "lazy" */ './lazy');
  await import(computed);
}
