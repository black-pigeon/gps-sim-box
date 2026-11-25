function report=test_lnav_word()
% Detects parity tap errors, wrong D30 inversion, and dropped cross-word state.
assert(~isempty(which('gnss.gps_lnav_word')),'LNAV word encoder is not implemented');
assert(~isempty(which('gnss.gps_lnav_decode')),'LNAV word checker is not implemented');
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
ref=jsondecode(fileread(fullfile(root,'build/reference/gps-reference.json')));
for k=1:numel(ref.lnav_words)
    v=ref.lnav_words(k);
    [word,next,data]=gnss.gps_lnav_word(v.data,v.previous,logical(v.terminate));
    assert(double(word)==v.word,'LNAV word disagrees with independent C reference');
    assert(double(next)==mod(v.word,4),'Wrong D29/D30 state');
    [recovered,state]=gnss.gps_lnav_decode(word,v.previous);
    assert(isequal(data,recovered) && isequal(state,next));
    if v.terminate
        assert(next==0 && floor(double(data)/4)==floor(v.data/4),'Termination changes information bits');
    else
        assert(double(data)==v.data,'Unexpected source data modification');
    end
end
% Hand-derived table: a zero payload with previous D29/D30 = 00/01/10/11.
expected=uint32([0 hex2dec('3FFFFFD6') 41 hex2dec('3FFFFFFF')]);
for previous=0:3
    word=gnss.gps_lnav_word(0,previous,false);
    assert(word==expected(previous+1),'Zero-payload ICD parity/inversion vector');
end
word=gnss.gps_lnav_word(hex2dec('123456'),3,false);
for bit=1:30
    damaged=bitxor(word,bitshift(uint32(1),bit-1));
    reject(@() gnss.gps_lnav_decode(damaged,3));
end
for previous=0:2,reject(@() gnss.gps_lnav_decode(word,previous));end
reject(@() gnss.gps_lnav_word(2^24,0,false));
reject(@() gnss.gps_lnav_word(-1,0,false));
reject(@() gnss.gps_lnav_word(0,4,false));
reject(@() gnss.gps_lnav_word(0,0,2));
reject(@() gnss.gps_lnav_decode(2^30,0));
fprintf('LNAV word parity: %d independent vectors, inversion/state and all 30 single-bit errors passed\n',numel(ref.lnav_words));
report=struct('independent_vectors',numel(ref.lnav_words), ...
    'prior_states',4,'single_bit_error_positions',30);
end

function reject(f)
failed=false;try,f();catch ex,failed=startsWith(ex.identifier,'gnss:');end
assert(failed,'Invalid LNAV word or arguments accepted');
end
