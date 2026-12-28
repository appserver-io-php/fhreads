--TEST--
synchronized() hands the monitor to the only sleeping thread if its owner takes it again at once
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

/* Holds the monitor far longer than others spin and leaves it for a moment only.
 * Who is merely woken nearly always comes too late. */
class Greedy extends Thread {
    public function __construct(public $o, public $control) {}
    public function run() {
        $control = $this->control;
        $hold = function () {
            $end = hrtime(true) + 200000;
            while (hrtime(true) < $end);
        };
        sync_inc($control, 'running');
        $end = hrtime(true) + 5e9;
        while (!isset($control['stop'])) {
            if (hrtime(true) > $end) {
                $control['starved'] = true;
                break;
            }
            for ($i = 0; $i < 20; $i++) $this->o->synchronized($hold);
        }
    }
}
$o = new Threaded;
$control = new Threaded;
$greedy = [];
for ($i = 0; $i < 1; $i++) ($greedy[] = new Greedy($o, $control))->start();
sync_until($control, 'running', 1);
$nothing = function () {};
/* little more than 1 ms each */
for ($i = 0; $i < 600 && !isset($control['starved']); $i++) $o->synchronized($nothing);
$control['stop'] = true;
foreach ($greedy as $t) $t->join();
echo isset($control['starved']) ? "starved after $i\n" : "done\n";
?>
--EXPECT--
done
