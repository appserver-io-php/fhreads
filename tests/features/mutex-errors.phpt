--TEST--
Mutex: invalid handles, recursion, ownership and destroy
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

$m = Mutex::create(true);
echo 'lock twice: ', thrown(fn() => Mutex::lock($m)), "\n";
var_dump(Mutex::trylock($m));
echo 'destroy locked: ', thrown(fn() => Mutex::destroy($m)), "\n";
var_dump(Mutex::unlock($m));
var_dump(Mutex::trylock($m));
var_dump(Mutex::unlock($m, true));

foreach (['destroyed' => $m, 'zero' => 0, 'negative' => -1, 'garbage' => 0x7fffdeadbeef, 'max' => PHP_INT_MAX] as $name => $handle) {
    echo $name, ': ', thrown(fn() => Mutex::lock($handle)), ' ', thrown(fn() => Mutex::trylock($handle)), ' ',
        thrown(fn() => Mutex::unlock($handle)), ' ', thrown(fn() => Mutex::destroy($handle)), "\n";
}

$c = Cond::create();
echo 'cond as mutex: ', thrown(fn() => Mutex::lock($c)), "\n";
Cond::destroy($c);
echo 'new: ', thrown(fn() => new Mutex) === 'nothing' ? 'accepted' : 'refused', "\n";
?>
--EXPECT--
lock twice: RuntimeException
bool(false)
destroy locked: RuntimeException
bool(true)
bool(true)
bool(true)
destroyed: RuntimeException RuntimeException RuntimeException RuntimeException
zero: RuntimeException RuntimeException RuntimeException RuntimeException
negative: RuntimeException RuntimeException RuntimeException RuntimeException
garbage: RuntimeException RuntimeException RuntimeException RuntimeException
max: RuntimeException RuntimeException RuntimeException RuntimeException
cond as mutex: RuntimeException
new: refused
