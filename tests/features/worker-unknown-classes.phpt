--TEST--
Classes declared after the worker was started are transferred on stack()
--FILE--
<?php
$w = new Worker;
$w->start();

if (true) {
    interface Contract { const VERSION = 3; }
    trait Greets { protected $greeting = 'hello'; public function greet() { return $this->greeting . ' ' . static::NAME; } }
    abstract class AbstractTask extends Threaded implements Contract {
        use Greets;
        const NAME = 'nobody';
        protected static $created = 0;
        abstract protected function work();
        public function run() { $this->result = $this->work(); }
    }
    class Payload { public $data = [1]; }
    final class ConcreteTask extends AbstractTask {
        const NAME = parent::NAME . '!';
        public $result;
        public ?Payload $payload = null;
        protected function work() {
            return [$this->greet(), self::VERSION, self::$created, $this->payload->data, $this->payload instanceof Payload];
        }
        public static function create() {
            self::$created++;
            $task = new self;
            $task->payload = new Payload;
            return $task;
        }
    }
}
$task = ConcreteTask::create();
$w->stack($task);
$anonymous = [];
for ($i = 0; $i < 3; $i++) {
    $w->stack($anonymous[$i] = new class($i) extends AbstractTask {
        const NAME = 'anonymous';
        public $i;
        public $result;
        public function __construct($i) { $this->i = $i; }
        protected function work() { return $this->greet() . $this->i; }
    });
}
$w->shutdown();
echo json_encode($task->result), "\n";
foreach ($anonymous as $task) {
    echo $task->result, "\n";
}
?>
--EXPECT--
["hello nobody!",3,1,[1],true]
hello anonymous0
hello anonymous1
hello anonymous2
