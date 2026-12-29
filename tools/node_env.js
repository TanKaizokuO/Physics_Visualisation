// node_env.js: --pre-js for the test, interface test and benchmark builds
// that run in Node (see the Makefile). Emscripten keeps its own environment
// for getenv(), so copy the variables the C code reads from the real one.
// shared/results.h reads RESULTS_DIR; everything else is left alone.
Module['preRun'] = [].concat(Module['preRun'] || [], function copyEnvironment() {
  if (typeof ENV !== 'object' || typeof process !== 'object' || !process.env) return;
  for (const name of ['RESULTS_DIR']) {
    if (process.env[name] !== undefined) ENV[name] = process.env[name];
  }
});
