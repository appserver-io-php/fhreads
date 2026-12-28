--TEST--
isset, empty, ?? and unset on properties and offsets
--FILE--
<?php
class T extends Threaded {
    public $null = null;
    public $zero = 0;
    public $nested;
}
$t = new T;
$t->nested = ['a' => ['b' => null, 'c' => 1]];
$t->child = new Threaded;
$t->child['x'] = ['y' => 'z'];

var_dump(isset($t->null), isset($t->zero), isset($t->missing), isset($t['zero']), isset($t['missing']));
var_dump(empty($t->zero), empty($t['nested']), empty($t->missing));
var_dump(isset($t->nested['a']['b']), isset($t->nested['a']['c']), isset($t['nested']['a']['x']));
var_dump(isset($t->child['x']['y']), isset($t->child->x['n']), isset($t->missing->x['n']));
var_dump($t->null ?? 'default', $t->missing ?? 'default', $t['missing'] ?? 'default', $t['zero'] ?? 'default');
var_dump($t->missing?->foo ?? 'default', $t->child['x']['y'] ?? 'default');

$t->null ??= 'set';
$t['fresh'] ??= 'set';
$t->zero ??= 'not set';
var_dump($t->null, $t['fresh'], $t->zero);

unset($t->fresh, $t['zero'], $t->missing, $t['missing']);
var_dump(isset($t['fresh']), isset($t->zero), count($t));
?>
--EXPECT--
bool(false)
bool(true)
bool(false)
bool(true)
bool(false)
bool(true)
bool(false)
bool(true)
bool(false)
bool(true)
bool(false)
bool(true)
bool(false)
bool(false)
string(7) "default"
string(7) "default"
string(7) "default"
int(0)
string(7) "default"
string(1) "z"
string(3) "set"
string(3) "set"
int(0)
bool(false)
bool(false)
int(3)
