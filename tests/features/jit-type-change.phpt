--TEST--
Members that change their type independently of the code that reads them
--INI--
opcache.enable_cli=1
opcache.jit=tracing
opcache.jit_buffer_size=32M
--FILE--
<?php
/* merge() hides the type of the new value from the trace; leaks are reported by
 * debug builds */
function prop($t, $list, $n) {
    for ($i = $x = 0; $i < $n; $i++) { $t->merge($list[$i & 1023]); $m = $t->m; if (is_int($m)) $x++; }
    return $x;
}
function coalesce($t, $list, $n) {
    for ($i = $x = 0; $i < $n; $i++) { $t->merge($list[$i & 1023]); $m = $t->m ?? 1; if (is_int($m)) $x++; }
    return $x;
}
function dim($t, $list, $n) {
    for ($i = $x = 0; $i < $n; $i++) { $t->merge($list[$i & 1023]); $m = $t['m']; if (is_int($m)) $x++; }
    return $x;
}
function cached($t, $list, $n) {
    for ($i = $x = 0; $i < $n; $i++) {
        $t->merge($list[$i & 1023]);
        $m = $t->m; $m = $t->m; $m = $t->m;
        if (is_int($m)) $x++;
    }
    return $x;
}
foreach (['string' => fn($i) => "s$i", 'array' => fn($i) => [$i, "s$i"], 'float' => fn($i) => $i + 0.5] as $name => $make) {
    $list = [];
    for ($i = 0; $i < 1024; $i++) $list[] = ['m' => $i < 600 ? $i : $make($i)];
    foreach (['prop', 'coalesce', 'dim', 'cached'] as $f) {
        echo $name, ' ', $f, ' ', $f(new Threaded, $list, 10240), "\n";
    }
}
?>
--EXPECT--
string prop 6000
string coalesce 6000
string dim 6000
string cached 6000
array prop 6000
array coalesce 6000
array dim 6000
array cached 6000
float prop 6000
float coalesce 6000
float dim 6000
float cached 6000
