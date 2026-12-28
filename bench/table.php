<?php
/* Merges result files into a Markdown table: the median of repeated lines of a file; a
 * later file wins. ± marks values whose repetitions differ by more than 15 %. */
$rows = $impls = $noisy = [];
foreach (array_slice($argv, 1) as $file) {
	$values = [];
	foreach (file($file, FILE_IGNORE_NEW_LINES | FILE_SKIP_EMPTY_LINES) as $line) {
		if (count($f = explode("\t", $line)) !== 3) { fwrite(STDERR, "ignored: $line\n"); continue; }
		$values[$f[0]][$f[1]][] = (float) $f[2];
		$impls[$f[1]] = true;
	}
	foreach ($values as $name => $row) foreach ($row as $impl => $v) {
		sort($v);
		$rows[$name][$impl] = ($v[intdiv(count($v) - 1, 2)] + $v[intdiv(count($v), 2)]) / 2;
		$noisy[$name][$impl] = end($v) > 1.15 * $v[0];
	}
}
$impls = array_values(array_intersect(['fhreads', 'pmmpthread', 'parallel', 'swoole', 'php', 'php85'], array_keys($impls)));
$rivals = array_intersect(['pmmpthread', 'parallel', 'swoole'], $impls);
$ratio = $rivals && in_array('fhreads', $impls);

function show(string $name, ?float $v): string {
	if ($v === null) return '–';
	if (str_ends_with($name, '_x')) return sprintf('%.2f x', $v);
	if (str_ends_with($name, '_per_s')) {
		return $v >= 1e6 ? sprintf('%.1f M/s', $v / 1e6) : ($v >= 1e4 ? sprintf('%.0f k/s', $v / 1e3) : sprintf('%.0f /s', $v));
	}
	return $v >= 1e5 ? sprintf('%.0f µs', $v / 1e3) : ($v >= 1e3 ? sprintf('%.1f µs', $v / 1e3) : sprintf('%.1f ns', $v));
}
$head = ['benchmark', ...$impls];
if ($ratio) $head[] = 'fhreads vs best rival';
echo '| ', implode(' | ', $head), " |\n|---", str_repeat('|---:', count($head) - 1), "|\n";
foreach ($rows as $name => $row) {
	$cells = [preg_replace('/_(ns|per_s|x)$/', '', $name)];
	foreach ($impls as $i) $cells[] = show($name, $row[$i] ?? null) . (($noisy[$name][$i] ?? false) ? ' ±' : '');
	if ($ratio) {
		$others = array_intersect_key($row, array_flip($rivals));
		$less = str_ends_with($name, '_ns');
		$best = $others ? ($less ? min($others) : max($others)) : 0;
		$a = str_ends_with($name, '_seq_per_s') ? 0 : $row['fhreads'] ?? 0; /* that is PHP itself */
		if ($a && $best) {
			$factor = $less ? $best / $a : $a / $best;
			$text = sprintf('%.2f x (%s)', $factor, array_search($best, $others));
			$cells[] = $factor < 1 ? "**$text**" : $text;
		} else {
			$cells[] = '–';
		}
	}
	echo '| ', implode(' | ', $cells), " |\n";
}
