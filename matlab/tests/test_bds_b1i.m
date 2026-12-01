function test_bds_b1i()
% Vectors from unmodified GNSS-SDR v0.0.19 integer code generator.
fixture=splitlines(string(fileread(fullfile(fileparts(mfilename('fullpath')), ...
    'b1i-gnss-sdr-0.0.19.sha256'))));
fixture=fixture(strlength(fixture)>0);
assert(numel(fixture)==63);
for prn=1:63
    chips=gnss.bds_b1i(prn);
    assert(isa(chips,'uint8') && isequal(size(chips),[1 2046]) && all(chips<=1));
    md=java.security.MessageDigest.getInstance('SHA-256');
    md.update(int8(chips));
    assert(string(lower(reshape(dec2hex(typecast(md.digest(),'uint8'),2).',1,[])))==fixture(prn), ...
        'B1I differs for PRN %d',prn);
end
for prn={0,64,NaN,1+1i,6.5,'6',[6 7]}
    try
        gnss.bds_b1i(prn{1});
        error('Expected invalid PRN');
    catch exc
        assert(strcmp(exc.identifier,'gnss:InvalidPrn'));
    end
end
fprintf('BDS B1I: all 63 PRNs match independent 2046-chip references\n');
end
