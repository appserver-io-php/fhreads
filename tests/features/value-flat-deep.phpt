--TEST--
Storing deeply nested arrays throws instead of overflowing the stack, whatever its size
--SKIPIF--
<?php if (in_array(getenv('FH_VARIANT'), ['asan', 'tsan'])) die('skip the stack limit is not reliable with sanitizers'); ?>
--INI--
memory_limit=512M
--FILE--
<?php
/* Every depth between "fits" and "refused at once" has to work. */
$object = new Threaded;
$fiber = new Fiber(function () use ($object) {
	$results = [];
	for ($depth = 2000; $depth <= 40000; $depth += 500) {
		$array = [1];
		for ($i = 0; $i < $depth; $i++) {
			$array = [$array];
		}
		try {
			$object->value = $array;
			$results['stored'] = true;
		} catch (RuntimeException $e) {
			$results[$e->getMessage()] = true;
		}
		/* freeing it at once would need the stack as well */
		while (is_array($array)) {
			$inner = reset($array);
			$array = null;
			$array = $inner;
		}
	}
	print_r(array_keys($results));
});
$fiber->start();
?>
--EXPECT--
Array
(
    [0] => stored
    [1] => fhreads cannot store array: nesting is too deep
)
