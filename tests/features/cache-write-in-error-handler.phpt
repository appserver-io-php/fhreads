--TEST--
A string that is stored while the engine is changing it in place reads the same in all threads
--FILE--
<?php
$object = new Threaded;
$string = strrev(str_repeat('a', 20));
set_error_handler(function () use ($object, &$string) {
	$object->value = 1;
	$object->value;
	$object->value;
	$object->value = $string; /* the first byte is assigned after this handler */
	return true;
});
$string[0] = 'XY';
$own = $object->value;
$thread = new class($object) extends Thread {
	public function __construct(public $object) {}
	public function run() {
		$this->seen = $this->object->value;
	}
};
$thread->start();
$thread->join();
var_dump($own === $thread->seen);
?>
--EXPECT--
bool(true)
