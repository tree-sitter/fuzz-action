#!/usr/bin/env perl

use strict;
use warnings;

use Cwd 'abs_path';
use File::Spec::Functions 'abs2rel';

$| = 1;

my $workspace = defined $ENV{GITHUB_WORKSPACE} ? abs_path($ENV{GITHUB_WORKSPACE}) : undef;

sub format_loc {
  my ($raw_file, $line, $col) = @_;
  return '' unless defined $raw_file;
  my $abs = abs_path($raw_file);
  return '' unless defined $abs;
  my $rel;
  if (defined $workspace) {
    return '' unless $abs eq $workspace || index($abs, "$workspace/") == 0;
    $rel = abs2rel($abs, $workspace);
  } else {
    $rel = $abs;
  }
  my $loc = "file=$rel";
  $loc .= ",line=$line" if defined $line;
  $loc .= ",col=$col" if defined $col;
  return "$loc,";
}

sub emit {
  my ($level, $title, $msg, $file, $line, $col) = @_;
  $msg =~ s/\r?\n$//;
  my $loc = format_loc($file, $line, $col);
  print "::${level} ${loc}title=${title}::${msg}\n";
}

while (my $line = <>) {
  if ($line =~ /(?<file>[^:\s]+):(?<line>[0-9]+)(?::(?<col>[0-9]+))?: runtime error: (?<msg>.+)/) {
    emit('notice', 'Sanitizer', $+{msg}, $+{file}, $+{line}, $+{col});
  } elsif ($line =~ /SUMMARY: AddressSanitizer: (?<id>[A-Za-z-]+) (?<file>[^:\s]+):(?<line>[0-9]+)(?::(?<col>[0-9]+))? (?<msg>.+)/) {
    my $msg = join(' ', split('-', $+{id}), $+{msg});
    emit('error', 'Sanitizer', $msg, $+{file}, $+{line}, $+{col});
  } elsif ($line =~ /SUMMARY: AddressSanitizer: (?<msg>[^0-9].+)/) {
    emit('error', 'Sanitizer', $+{msg});
  } elsif ($line =~ /ERROR: LeakSanitizer:/) {
    my $found = 0;
    while (defined(my $next = <>)) {
      if ($next =~ /#[0-9]+ 0x[a-f0-9]+ (?<msg>in [A-Za-z0-9_]+) (?<file>[^:\s]+):(?<line>[0-9]+)(?::(?<col>[0-9]+))?/) {
        next if $+{msg} =~ /in (?:__interceptor_|malloc|calloc|realloc)/;
        emit('error', 'Sanitizer', "detected memory leak $+{msg}", $+{file}, $+{line}, $+{col});
        $found = 1;
        last;
      }
      last if $next =~ /^SUMMARY:/;
    }
    emit('error', 'Sanitizer', 'detected memory leak') unless $found;
  } elsif ($line =~ /ERROR: libFuzzer: out-of-memory/) {
    my $found = 0;
    while (defined(my $next = <>)) {
      if ($next =~ /^Live Heap Allocations/) {
        emit('error', 'Sanitizer', 'out of memory (potential infinite loop)');
        $found = 1;
        last;
      }
      if ($next =~ /#[0-9]+ 0x[a-f0-9]+ (?<msg>in [A-Za-z0-9_:]+) (?<file>[^:\s]+):(?<line>[0-9]+)(?::(?<col>[0-9]+))?/) {
        next if $+{msg} =~ /in (?:__|fuzzer::)/;
        emit('error', 'Sanitizer', "out of memory $+{msg}", $+{file}, $+{line}, $+{col});
        $found = 1;
        last;
      }
      last if $next =~ /^SUMMARY:/;
    }
    emit('error', 'Sanitizer', 'out of memory') unless $found;
  } elsif ($line =~ /ERROR: libFuzzer: (?<msg>timeout .+)/) {
    emit('error', 'Fuzzer', $+{msg});
  } elsif ($line =~ /(?<file>[^:\s]+):(?<line>[0-9]+): (?<func>[^:]+): (?<msg>Assertion .+ failed\.)/) {
    emit('error', 'Fuzzer', "$+{func}: $+{msg}", $+{file}, $+{line}, undef);
  }
}
