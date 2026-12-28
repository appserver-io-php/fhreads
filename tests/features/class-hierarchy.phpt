--TEST--
Classes, interfaces, aliases and constants
--FILE--
<?php
foreach ([
    'Stackable' => 'Threaded', 'Volatile' => 'Threaded', 'Collectable' => 'Threaded',
    'Thread' => 'Threaded', 'Worker' => 'Thread',
] as $class => $parent) {
    if (!is_a($class, $parent, true)) {
        echo "$class is not a $parent\n";
    }
}
var_dump((new ReflectionClass('Stackable'))->getName());
$interfaces = class_implements('Threaded');
sort($interfaces);
echo implode(' ', $interfaces), "\n";
var_dump(is_subclass_of('Pool', 'Threaded'), is_subclass_of('Mutex', 'Threaded'));
foreach (['ALL', 'NONE', 'INI', 'CONSTANTS', 'FUNCTIONS', 'CLASSES', 'INCLUDES', 'COMMENTS'] as $name) {
    printf("PTHREADS_INHERIT_%s = 0x%x\n", $name, constant("PTHREADS_INHERIT_$name"));
}
printf("PTHREADS_ALLOW_HEADERS = 0x%x\n", PTHREADS_ALLOW_HEADERS);
printf("PTHREADS_ALLOW_GLOBALS = 0x%x\n", PTHREADS_ALLOW_GLOBALS);
?>
--EXPECT--
string(8) "Threaded"
ArrayAccess Countable IteratorAggregate Traversable
bool(false)
bool(false)
PTHREADS_INHERIT_ALL = 0x111111
PTHREADS_INHERIT_NONE = 0x0
PTHREADS_INHERIT_INI = 0x1
PTHREADS_INHERIT_CONSTANTS = 0x10
PTHREADS_INHERIT_FUNCTIONS = 0x100
PTHREADS_INHERIT_CLASSES = 0x1000
PTHREADS_INHERIT_INCLUDES = 0x10000
PTHREADS_INHERIT_COMMENTS = 0x100000
PTHREADS_ALLOW_HEADERS = 0x10000000
PTHREADS_ALLOW_GLOBALS = 0x1000000
