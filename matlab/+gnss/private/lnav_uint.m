function value = lnav_uint(value,width,name)
% Reject before integer conversion: MATLAB uint casts saturate/round.
if ~(isnumeric(value) || islogical(value)) || ~isscalar(value) ...
        || ~isreal(value) || ~isfinite(value) || value~=fix(value) ...
        || value<0 || double(value)>2^width-1
    error('gnss:LnavArgument','%s must be an unsigned %d-bit integer',name,width);
end
value=uint32(value);
end
