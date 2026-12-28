--TEST--
Values that cannot be copied throw and leave the member unchanged
--FILE--
<?php
function generator() {
    yield 1;
}

$holder = new stdClass;
$holder->generator = generator();
$values = [
    'generator' => generator(),
    'fiber' => new Fiber(function () {}),
    'in array' => [1, [generator()]],
    'in object' => $holder,
];
$t = new Threaded;
$t->member = 'old';
foreach ($values as $name => $value) {
    foreach ([
        'property' => function () use ($t, $value) { $t->member = $value; },
        'offset' => function () use ($t, $value) { $t['member'] = $value; },
        'append' => function () use ($t, $value) { $t[] = $value; },
    ] as $kind => $write) {
        try {
            $write();
            echo "$name/$kind: stored\n";
        } catch (RuntimeException $e) {
            echo "$name/$kind: ", get_class($e), ' ', $e->getMessage() !== '' ? 'with message' : '', "\n";
        }
    }
}
var_dump($t->member, count($t));
?>
--EXPECT--
generator/property: RuntimeException with message
generator/offset: RuntimeException with message
generator/append: RuntimeException with message
fiber/property: RuntimeException with message
fiber/offset: RuntimeException with message
fiber/append: RuntimeException with message
in array/property: RuntimeException with message
in array/offset: RuntimeException with message
in array/append: RuntimeException with message
in object/property: RuntimeException with message
in object/offset: RuntimeException with message
in object/append: RuntimeException with message
string(3) "old"
int(1)
