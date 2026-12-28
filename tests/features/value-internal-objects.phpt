--TEST--
Objects of internal classes: date, SPL containers
--FILE--
<?php
class T extends Thread {
    public $in;
    public $out;

    public function run() {
        $values = $this->in;
        $this->out = [
            $values['immutable']->format(DATE_ATOM),
            $values['mutable']->format('Y-m-d e'),
            $values['interval']->format('%d %h'),
            $values['zone']->getName(),
            $values['arrayobject']->getArrayCopy(),
            $values['fixed']->toArray(),
            iterator_to_array($values['queue'], false),
            $values['immutable']->add($values['interval']),
        ];
    }
}

$queue = new SplQueue;
$queue[] = 'a';
$queue[] = ['b'];
$t = new T;
$t->in = [
    'immutable' => new DateTimeImmutable('2026-12-28 10:11:12', new DateTimeZone('Europe/Berlin')),
    'mutable' => new DateTime('2020-02-29', new DateTimeZone('UTC')),
    'interval' => new DateInterval('P2DT3H'),
    'zone' => new DateTimeZone('America/New_York'),
    'arrayobject' => new ArrayObject(['x' => 1]),
    'fixed' => SplFixedArray::fromArray([1, 2]),
    'queue' => $queue,
];
$t->start();
$t->join();
$sum = $t->out;
var_dump($sum[7] == new DateTimeImmutable('2026-12-30 13:11:12', new DateTimeZone('Europe/Berlin')));
unset($sum[7]);
echo json_encode($sum, JSON_UNESCAPED_SLASHES), "\n";
?>
--EXPECT--
bool(true)
["2026-12-28T10:11:12+01:00","2020-02-29 UTC","2 3","America/New_York",{"x":1},[1,2],["a",["b"]]]
