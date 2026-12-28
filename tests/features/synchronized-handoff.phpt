--TEST--
synchronized() hands the monitor to sleeping threads if others take it again at once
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
        $end = hrtime(true) + 6e9;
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
for ($i = 0; $i < 4; $i++) ($greedy[] = new Greedy($o, $control))->start();
sync_until($control, 'running', 4);
$nothing = function () {};
/* about 4 ms each */
for ($i = 0; $i < 50 && !isset($control['starved']); $i++) $o->synchronized($nothing);
$control['stop'] = true;
foreach ($greedy as $t) $t->join();
echo isset($control['starved']) ? "starved after $i\n" : "done\n";
?>
--EXPECT--
done
