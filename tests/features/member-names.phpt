--TEST--
Properties and offsets are the same members, numeric strings are ints
--FILE--
<?php
$t = new Threaded;
$t['x'] = 1;
$t->y = 2;
var_dump($t->x, $t['y']);

$t[5] = 'int';
var_dump($t['5'], $t->{'5'}, $t->{5}, isset($t->{'5'}));
$t['5'] = 'string';
$t->{'5'} = 'property';
var_dump($t[5], count($t));
$t['-3'] = 'negative';
var_dump($t[-3]);

/* these are strings, not numbers */
$t['05'] = 'a';
$t['5.0'] = 'b';
$t[' 5'] = 'c';
var_dump($t[5], count($t));

$t[] = 'appended';
var_dump($t[6]);

foreach ($t as $key => $value) {
    echo json_encode($key), ' ';
}
echo "\n";
?>
--EXPECT--
int(1)
int(2)
string(3) "int"
string(3) "int"
string(3) "int"
bool(true)
string(8) "property"
int(3)
string(8) "negative"
string(8) "property"
int(7)
string(8) "appended"
"x" "y" 5 -3 "05" "5.0" " 5" 6 
