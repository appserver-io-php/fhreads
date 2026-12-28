--TEST--
README.md paints the same picture with one and with several threads
--SKIPIF--
<?php if (!is_file(getenv('FH_README') ?: __DIR__ . '/../../README.md')) die('skip no README.md'); ?>
--FILE--
<?php
$readme = getenv('FH_README') ?: __DIR__ . '/../../README.md';
// The arguments are already quoted for a shell.
$output = shell_exec(getenv('TEST_PHP_EXECUTABLE_ESCAPED') . ' ' . getenv('TEST_PHP_EXTRA_ARGS') . ' ' . escapeshellarg($readme) . ' 3');
$times = '%d thread\(s\): [\d.]+ seconds\n\n';
if (preg_match('~^(.*\n)' . sprintf($times, 1) . '(.*\n)' . sprintf($times, 3) . '[\d.]+ times as fast\n$~s', $output, $match)) {
    var_dump(substr_count($match[1], "\n"), $match[1] === $match[2]);
} else {
    var_dump(substr($output, 0, 2000));
}
?>
--EXPECT--
int(36)
bool(true)
