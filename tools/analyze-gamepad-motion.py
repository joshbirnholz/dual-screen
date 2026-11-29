#!/usr/bin/env python3
"""Fit GamePad sensor axes from the guided raw CSV; no calibration files generated."""
import argparse
import collections
import csv
import itertools
import json
import math
from pathlib import Path
import statistics


def analyze(path):
    lines=Path(path).read_text().splitlines()
    if '# result=complete' not in lines:
        raise ValueError('motion recording is incomplete')
    calibration=list(map(int,next(line for line in lines if line.startswith('# factory,')).split(',')[1:]))
    stages=collections.defaultdict(list)
    for row in csv.DictReader(line for line in lines if not line.startswith('#')):
        stages[row['stage']].append({key:int(value) for key,value in row.items() if key!='stage'})
    expected={'screen_up':(0,1,0),'screen_down':(0,-1,0),'upright':(0,0,-1),
              'upside_down':(0,0,1),'right_down':(-1,0,0),'left_down':(1,0,0)}
    gravity={stage:[statistics.median((r[f'accel_{i}']-calibration[i])/abs(calibration[i+3]-calibration[i]) for r in stages[stage]) for i in range(3)] for stage in expected}
    fits=[]
    for axes in itertools.permutations(range(3)):
        for signs in itertools.product((-1,1),repeat=3):
            error=sum((signs[i]*gravity[stage][axes[i]]-target[i])**2 for stage,target in expected.items() for i in range(3))
            fits.append((error,[signs[i]*(axes[i]+1) for i in range(3)]))
    fits.sort()
    still=[row for stage in expected for row in stages[stage]]
    bias=[statistics.median(row[f'gyro_{i}'] for row in still) for i in range(3)]
    gyro_axes=[None]*3
    rotations={}
    for stage,output,positive in [('tilt_top_away',0,-1),('turn_screen_left',2,1),('roll_right',1,-1)]:
        rows=stages[stage]
        integral=[sum(((a[f'gyro_{i}']+b[f'gyro_{i}'])/2-bias[i])*(b['elapsed_ms']-a['elapsed_ms'])/1000 for a,b in zip(rows,rows[1:])) for i in range(3)]
        order=sorted(range(3),key=lambda i:abs(integral[i]),reverse=True)
        dominance=abs(integral[order[0]])/max(abs(integral[order[1]]),1)
        if dominance<1.5:
            raise ValueError(f'{stage}: rotation is not isolated enough to identify its axis')
        gyro_axes[output]=(order[0]+1)*(positive if integral[order[0]]>0 else -positive)
        rotations[stage]={'raw_integral':integral,'dominance':dominance}
    if len({abs(axis) for axis in gyro_axes})!=3:
        raise ValueError('directed rotations did not identify three distinct axes')
    return {'convention':'signed one-based raw axes, in SDL x/y/z order',
            'accel_axes':fits[0][1],'accel_rms_g':math.sqrt(fits[0][0]/18),
            'accel_runner_up_error_ratio':fits[1][0]/max(fits[0][0],1e-12),
            'gyro_axes':gyro_axes,'rotations':rotations,
            'gyro_gain':'not fitted; factory speed units require independent verification'}


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('csv')
    print(json.dumps(analyze(parser.parse_args().csv),indent=2))
