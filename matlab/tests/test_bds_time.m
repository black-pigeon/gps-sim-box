function test_bds_time()
% Nominal GPST/BDT conversion, including unequal rollover boundaries.
check('GPST', 1356, 14, 0, 0);
check('BDT', 0, 0, 1356, 14);
check('GPST', 2190, 518400, 834, 518386);
check('GPST', 1357, 0, 0, 604786);
check('GPST', 1357, 13.875, 0, 604799.875);
check('GPST', 1357, 14, 1, 0);
check('GPST', 1357, 14-eps(14), 0, 604800-eps(604800));
check('BDT', 0, 604799.875, 1357, 13.875);
for input={ {'GPST',1356,13.875}, {'GPST',1355,604799.875}, ...
            {'GPST',2190,604800}, {'GPST',2190,NaN}, {'BDT',0,-1}, ...
            {'BDT',-1,0}, {'BDT',1.5,0}, {'UTC',2022,0} }
    args=input{1};
    try
        gnss.bds_time(args{:});
        error('gnss:UnexpectedAccept','Invalid time accepted');
    catch ex
        assert(strcmp(ex.identifier,'gnss:InvalidTime'), ex.message);
    end
end
fprintf('Nominal GPST/BDT epoch and independent week-boundary vectors passed\n');
end

function check(system,w,s,out_week,out_tow)
t=gnss.bds_time(system,w,s);
assert(t.week==out_week && t.tow==out_tow);
end
