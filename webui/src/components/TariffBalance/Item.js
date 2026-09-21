import { Component } from 'react';
import PropTypes from 'prop-types';

import styled from 'styled-components';
import oc from 'open-color';
import { media } from 'helpers/style-utils';

import EditIcon from 'react-icons/lib/md/edit';
import DeleteIcon from 'react-icons/lib/md/delete';

import { Tooltip, Spinner } from 'components';

const Sizer = styled.div`
  display: inline-block;
  width: 33.3%;
  padding: 0.5rem;

  ${p => p.disabled && 'opacity: 0.5; cursor: not-allowed;'};

  ${media.desktop`
    width: 50%;
  `}

  ${media.tablet`
    width: 100%;
  `}
`;

const Card = styled.div`
  position: relative;
  display: flex;
  flex-direction: column;

  background: white;
  box-shadow: 0 1px 3px rgba(0,0,0,0.12), 0 1px 2px rgba(0,0,0,0.24);
  border-left: 4px solid ${oc.indigo[5]};

  transition: all 0.3s cubic-bezier(.25,.8,.25,1);
  cursor: pointer;

  ${p => p.disabled && 'pointer-events: none;'}

  .actions {
    position: absolute;
    top: 0;
    right: 0;
    width: 6rem;
    height: 100%;
    display: flex;
    align-items: center;
    justify-content: center;

    opacity: 0;
  }

  &:hover {
    box-shadow: 0 3px 6px rgba(0,0,0,0.16), 0 3px 6px rgba(0,0,0,0.23);

    .actions {
      ${p => p.disabled ? 'opacity: 0;' : 'opacity: 1;'};
    }
  }
`;

const CircleButton = styled.div`
  height: 2rem;
  width: 2rem;
  display: flex;
  align-items: center;
  justify-content: center;
  margin: 1px;

  background: white;
  color: ${oc.gray[6]};

  border-radius: 1rem;
  font-size: 1.5rem;

  &:hover {
    color: ${oc.indigo[6]};
  }

  &.delete {
    &:hover {
      color: ${oc.pink[6]};
    }
  }
`

const Imsi = styled.div`
  padding-left: 1rem;
  color: ${oc.gray[8]};
  font-size: 1.25rem;
  line-height : 3rem;
`;

const Summary = styled.div`
  padding: 0 1rem 0.5rem 1rem;
  display: flex;
  gap: 1rem;

  .balance-summary {
    font-size: 0.75rem;
    color: ${oc.gray[5]};
    line-height: 1.5rem;
  }
`;

const SpinnerWrapper = styled.div`
  position: absolute;
  top: 0;
  right: 0;
  width: 4rem;
  height: 100%;
  display: flex;
  align-items: center;
  justify-content: center;
`

const propTypes = {
  balance: PropTypes.shape({
    imsi: PropTypes.string,
    data_available: PropTypes.number,
    data_total: PropTypes.number
  }),
  onView: PropTypes.func,
  onEdit: PropTypes.func,
  onDelete: PropTypes.func
}

class Item extends Component {
  static propTypes = {
    balance: PropTypes.shape({
      imsi: PropTypes.string,
      data_available: PropTypes.number,
      data_total: PropTypes.number
    }),
    onView: PropTypes.func,
    onEdit: PropTypes.func,
    onDelete: PropTypes.func
  }

  handleEdit = e => {
    e.stopPropagation();

    const {
      balance,
      onEdit,
    } = this.props;

    const {
      imsi
    } = balance;

    onEdit(imsi)
  }

  handleDelete = e => {
    e.stopPropagation();

    const {
      balance,
      onDelete
    } = this.props;

    const {
      imsi
    } = balance;

    onDelete(imsi)
  }

  formatBytes(bytes) {
    if (bytes === 0) return '0 B';
    const units = ['B', 'KB', 'MB', 'GB', 'TB'];
    const i = Math.floor(Math.log(bytes) / Math.log(1024));
    return (bytes / Math.pow(1024, i)).toFixed(1) + ' ' + units[i];
  }

  render() {
    const {
      handleEdit,
      handleDelete
    } = this;

    const {
      disabled,
      balance,
      onView,
      onEdit,
      onDelete
    } = this.props;

    const {
      imsi,
      data_available,
      data_total
    } = balance;

    return (
      <Sizer disabled={disabled}>
        <Card disabled={disabled} onClick={() => onView(imsi)}>
          <Imsi>{imsi}</Imsi>
          <Summary>
            <span className="balance-summary">
              Data: {this.formatBytes(data_available || 0)} / {this.formatBytes(data_total || 0)} available
            </span>
          </Summary>
          <div className="actions">
            <Tooltip content='Edit' width="60px">
              <CircleButton onClick={handleEdit}><EditIcon/></CircleButton>
            </Tooltip>
            <Tooltip content='Delete' width="60px">
              <CircleButton className="delete" onClick={handleDelete}><DeleteIcon/></CircleButton>
            </Tooltip>
          </div>
          {disabled && <SpinnerWrapper><Spinner sm/></SpinnerWrapper>}
        </Card>
      </Sizer>
    )
  }
}

export default Item;
