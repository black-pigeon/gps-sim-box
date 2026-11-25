function bits=gps_lnav_serialize(words)
%GPS_LNAV_SERIALIZE Subframe rows -> words 1..10 -> bits 30..1, on air.
if ~isnumeric(words) || ~isreal(words) || ~ismatrix(words) || isempty(words) ...
        || size(words,2)~=10 || any(~isfinite(words(:))) ...
        || any(words(:)~=fix(words(:))) || any(words(:)<0) || any(double(words(:))>2^30-1)
    error('gnss:LnavWords','Expected rows of ten unsigned 30-bit words');
end
sequence=reshape(uint32(words.'),1,[]);
bits=zeros(1,numel(sequence)*30,'uint8');
for k=1:numel(sequence)
    bits((k-1)*30+(1:30))=uint8(bitget(sequence(k),30:-1:1));
end
end
